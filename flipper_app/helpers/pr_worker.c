/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 T. Corven
 */
#include "pr_worker.h"
#include "pr_demo.h"
#include "../privacy_radar_i.h"

#include <expansion/expansion.h>
#include <furi_hal_power.h>
#include <furi_hal_serial.h>
#include <furi_hal_serial_control.h>
#include <momentum/momentum.h>

#define TAG "PrWorker"

#define PR_UART_BAUD      115200
#define PR_RX_BUF_SIZE    1024
#define PR_PING_PERIOD_MS 3000

/* ---- alert sequences (receive-only app: only vibro / LED / beep on the Flipper itself) ---- */
static const NotificationSequence sequence_alert_med = {
    &message_vibro_on,
    &message_red_255,
    &message_delay_100,
    &message_vibro_off,
    &message_red_0,
    &message_delay_100,
    &message_red_255,
    &message_delay_100,
    &message_red_0,
    NULL,
};

static const NotificationSequence sequence_alert_high = {
    &message_vibro_on,
    &message_red_255,
    &message_delay_250,
    &message_vibro_off,
    &message_red_0,
    &message_delay_100,
    &message_vibro_on,
    &message_red_255,
    &message_delay_250,
    &message_vibro_off,
    &message_red_0,
    &message_delay_100,
    &message_red_255,
    &message_delay_100,
    &message_red_0,
    NULL,
};

static const NotificationSequence sequence_alert_beep = {
    &message_note_c7,
    &message_delay_100,
    &message_sound_off,
    &message_delay_50,
    &message_note_c7,
    &message_delay_100,
    &message_sound_off,
    NULL,
};

struct PrWorker {
    PrApp* app;
    FuriThread* thread;
    volatile bool stop;
    bool started;
    uint32_t flags; /* accessed with atomics */

    /* settings snapshot taken at start */
    bool demo;
    bool mrd; /* Marauder backend */
    bool otg_5v;
    uint8_t scan_mode;
    uint8_t uart;

    /* UART resources */
    FuriHalSerialHandle* serial;
    FuriStreamBuffer* rx_stream;
    bool expansion_disabled;
    bool otg_by_us;
    bool no_reply; /* Marauder never answered */
    bool uart_failed;

    PrLineAssembler assembler;
    PrDemo* demo_gen;

    /* Marauder backend (only touched by the worker thread) */
    PrMarauderParser mrd_parser;
    PrMarauderSched mrd_sched;
    bool ble_confirmed; /* Marauder: BLE known to work (message parsed or sniffbt ran cleanly) */
};

/* A sniffbt-type step must run this long without "Bluetooth not supported" to confirm BLE. */
#define PR_BLE_CONFIRM_MS 2000

/* ---- event signalling ---- */

static void pr_worker_signal(PrWorker* w, uint32_t flag) {
    uint32_t prev = __atomic_fetch_or(&w->flags, flag, __ATOMIC_SEQ_CST);
    if(prev == 0) {
        /* No event outstanding: post one. The queue can never fill up because at most
         * one PrEventRefresh (plus the scenes' own events) is in flight at a time. */
        view_dispatcher_send_custom_event(w->app->view_dispatcher, PrEventRefresh);
    }
}

uint32_t pr_worker_take_flags(PrWorker* w) {
    return __atomic_exchange_n(&w->flags, 0, __ATOMIC_SEQ_CST);
}

/*
 * Store new caps in the link state (mutex held by the caller). Returns true if changed.
 * Sets the one-time "no BT" footer flag when BLE turns known-unavailable during a scan
 * that wanted BLE.
 */
static bool pr_worker_set_caps_locked(PrWorker* w, PrLinkState* link, PrCaps caps) {
    if(caps.yes == link->pcaps.yes && caps.known == link->pcaps.known) return false;
    PrCapState before = pr_caps_state(link->pcaps, 0, PR_CAP_BLE);
    PrCapState after = pr_caps_state(caps, 0, PR_CAP_BLE);
    if(before != PrCapStateNo && after == PrCapStateNo && !w->demo &&
       w->scan_mode != PrScanWifi) {
        link->bt_notice = true;
    }
    link->pcaps = caps;
    return true;
}

/* Recompute caps for the active backend. Worker thread only; takes the mutex. */
static void pr_worker_caps_refresh(PrWorker* w) {
    PrApp* app = w->app;
    bool changed;
    pr_lock(app);
    PrLinkState* link = &app->link;
    PrCaps caps;
    if(w->demo) {
        caps = pr_caps_demo();
    } else if(w->mrd) {
        caps = pr_caps_marauder(&w->mrd_parser.info, w->ble_confirmed);
        strlcpy(link->mrd_hw, w->mrd_parser.info.hardware, sizeof(link->mrd_hw));
    } else {
        caps = pr_caps_companion(link->hello, link->caps);
    }
    changed = pr_worker_set_caps_locked(w, link, caps);
    pr_unlock(app);
    if(changed) pr_worker_signal(w, PR_FLAG_LINK | PR_FLAG_REFRESH);
}

/* ---- UART ---- */

static void pr_worker_rx_isr(FuriHalSerialHandle* handle, FuriHalSerialRxEvent event, void* context) {
    PrWorker* w = context;
    if(event & FuriHalSerialRxEventData) {
        uint8_t byte = furi_hal_serial_async_rx(handle);
        furi_stream_buffer_send(w->rx_stream, &byte, 1, 0);
    }
}

static void pr_worker_send_command(PrWorker* w, const char* cmd, const char* arg) {
    if(!w->serial) return;
    char buf[48];
    size_t len = pr_protocol_build_command(buf, sizeof(buf), cmd, arg);
    if(len) furi_hal_serial_tx(w->serial, (const uint8_t*)buf, len);
}

/*
 * Marauder allowlist (DESIGN.md section 9). The ONLY bytes the app ever transmits to a
 * Marauder board. pr_marauder_sched_* already produce nothing else; this check is
 * defence in depth and drops (and logs) anything unexpected.
 */
static const char* const pr_mrd_allowed_cmds[] = {
    "stopscan\n",
    "info\n",
    "sniffbt\n",
    "sniffbt -t meta\n",
    "sniffbt -t flock\n",
    "remoteid scan\n",
    "scanall\n",
};

static bool pr_worker_mrd_cmd_allowed(const char* cmd, size_t len) {
    for(size_t i = 0; i < COUNT_OF(pr_mrd_allowed_cmds); i++) {
        if(strlen(pr_mrd_allowed_cmds[i]) == len && memcmp(pr_mrd_allowed_cmds[i], cmd, len) == 0) {
            return true;
        }
    }
    return false;
}

static void pr_worker_mrd_send(PrWorker* w, const char* cmd, size_t len) {
    if(!w->serial || len == 0) return;
    if(!pr_worker_mrd_cmd_allowed(cmd, len)) {
        FURI_LOG_E(TAG, "Blocked non-allowlisted Marauder command");
        return;
    }
    furi_hal_serial_tx(w->serial, (const uint8_t*)cmd, len);
}

static const char* pr_worker_mode_letter(const PrWorker* w) {
    switch(w->scan_mode) {
    case PrScanBle:
        return "B";
    case PrScanWifi:
        return "W";
    default:
        return "A";
    }
}

static FuriHalSerialId pr_worker_resolve_uart(const PrWorker* w) {
    switch(w->uart) {
    case PrUartUsart:
        return FuriHalSerialIdUsart;
    case PrUartLpuart:
        return FuriHalSerialIdLpuart;
    default:
        return momentum_settings.uart_esp_channel;
    }
}

static void pr_worker_fail(PrWorker* w, PrError err) {
    PrApp* app = w->app;
    pr_lock(app);
    app->link.error = err;
    app->link.running = false;
    pr_unlock(app);
    pr_worker_signal(w, PR_FLAG_ERROR);
}

/* Returns false (after reporting the error) when the UART cannot be used. */
static bool pr_worker_uart_open(PrWorker* w) {
    FuriHalSerialId id = pr_worker_resolve_uart(w);

    if(id == FuriHalSerialIdUsart) {
        /* The Expansion service owns USART while enabled. */
        Expansion* expansion = furi_record_open(RECORD_EXPANSION);
        expansion_disable(expansion);
        furi_record_close(RECORD_EXPANSION);
        w->expansion_disabled = true;
    }

    if(w->otg_5v && !furi_hal_power_is_otg_enabled()) {
        furi_hal_power_enable_otg();
        w->otg_by_us = true;
        furi_delay_ms(300); /* let the ESP32 module wake up */
    }

    w->serial = furi_hal_serial_control_acquire(id);
    if(!w->serial) {
        FURI_LOG_E(TAG, "UART %d busy", (int)id);
        return false;
    }

    w->rx_stream = furi_stream_buffer_alloc(PR_RX_BUF_SIZE, 1);
    furi_hal_serial_init(w->serial, PR_UART_BAUD);
    furi_hal_serial_async_rx_start(w->serial, pr_worker_rx_isr, w, false);
    return true;
}

static void pr_worker_uart_close(PrWorker* w) {
    if(w->serial) {
        if(w->mrd) {
            char cmd[24];
            size_t n = pr_marauder_sched_stop(&w->mrd_sched, cmd, sizeof(cmd));
            pr_worker_mrd_send(w, cmd, n);
        } else {
            pr_worker_send_command(w, "STOP", NULL);
        }
        furi_hal_serial_tx_wait_complete(w->serial);
        furi_hal_serial_async_rx_stop(w->serial);
        furi_hal_serial_deinit(w->serial);
        furi_hal_serial_control_release(w->serial);
        w->serial = NULL;
    }
    if(w->rx_stream) {
        furi_stream_buffer_free(w->rx_stream);
        w->rx_stream = NULL;
    }
    if(w->otg_by_us) {
        furi_hal_power_disable_otg();
        w->otg_by_us = false;
    }
    if(w->expansion_disabled) {
        Expansion* expansion = furi_record_open(RECORD_EXPANSION);
        expansion_enable(expansion);
        furi_record_close(RECORD_EXPANSION);
        w->expansion_disabled = false;
    }
}

/* ---- message ingestion ---- */

static void pr_worker_alert(PrWorker* w, PrConfidence conf, uint8_t alert_mode) {
    NotificationApp* n = w->app->notifications;
    if(conf >= PrConfHigh) {
        notification_message(n, &sequence_alert_high);
    } else {
        notification_message(n, &sequence_alert_med);
    }
    if(alert_mode == PrAlertVibroSound) notification_message(n, &sequence_alert_beep);
}

/* Mark the link as alive: any line received counts. Called without the mutex held. */
static void pr_worker_touch_link(PrWorker* w, uint32_t now) {
    PrApp* app = w->app;
    bool changed = false;
    pr_lock(app);
    if(!app->link.up) changed = true;
    app->link.up = true;
    app->link.has_rx = true;
    app->link.last_rx_tick = now;
    app->link.lines_ok++;
    pr_unlock(app);
    if(changed) pr_worker_signal(w, PR_FLAG_LINK | PR_FLAG_REFRESH);
}

/* Shared by both backends: HELLO/STAT bookkeeping, tracker ingest, alert, log. */
static void pr_worker_ingest(PrWorker* w, const PrMessage* msg, uint32_t now) {
    PrApp* app = w->app;
    bool send_start = false;
    bool do_alert = false;
    bool do_log = false;
    bool do_hit = false;
    bool hit_on = false;
    bool link_changed = false;
    bool changed = false;
    const char* log_event = NULL;
    PrDevice dev_copy;
    PrConfidence alert_conf = PrConfNone;
    uint8_t alert_mode = PrAlertOff;
    bool safe = false;

    pr_lock(app);
    PrLinkState* link = &app->link;
    safe = app->settings.safe_mode;
    hit_on = app->settings.hit_log;

    switch(msg->type) {
    case PrMsgHello:
        link_changed = true;
        link->hello = true;
        strlcpy(link->fw, msg->fw_version, sizeof(link->fw));
        strlcpy(link->chip, msg->chip, sizeof(link->chip));
        strlcpy(link->caps, msg->caps, sizeof(link->caps));
        if(!w->mrd) pr_worker_set_caps_locked(w, link, pr_caps_companion(true, link->caps));
        send_start = !w->mrd;
        break;
    case PrMsgStat:
        link->uptime_s = msg->uptime_s;
        link->ble_seen = msg->ble_seen;
        link->wifi_seen = msg->wifi_seen;
        link->dropped = msg->dropped;
        break;
    case PrMsgBle:
    case PrMsgWap:
    case PrMsgSta:
    case PrMsgRid: {
        PrDevice* dev = NULL;
        PrUpdateKind kind = pr_tracker_ingest(app->tracker, &app->sigdb, msg, now, &dev);
        if(dev && kind != PrUpdateNone) {
            if(kind == PrUpdateNew || kind == PrUpdateUpgraded) {
                changed = true;
                do_log = true;
                do_hit = true;
                log_event = (kind == PrUpdateNew) ? "NEW" : "UPGRADE";
                if(app->settings.alert != PrAlertOff && !dev->alerted &&
                   dev->confidence >= app->settings.alert_at &&
                   (app->settings.cat_mask & (1u << dev->category))) {
                    dev->alerted = true;
                    do_alert = true;
                    alert_conf = dev->confidence;
                    alert_mode = app->settings.alert;
                }
            } else if(msg->type == PrMsgRid && msg->rid.has_location) {
                do_log = true;
                log_event = "RID";
            }
            if(do_log) dev_copy = *dev;
        }
        break;
    }
    default:
        break;
    }
    pr_unlock(app);

    /* everything below runs without the mutex */
    if(send_start) pr_worker_send_command(w, "START", pr_worker_mode_letter(w));
    if(do_log && app->logger) pr_logger_log(app->logger, log_event, &dev_copy, safe);
    if(do_hit && hit_on && app->hitlog) {
        const char* backend = w->demo ? "Demo" : w->mrd ? "Marauder" : "Burned FW";
        pr_hitlog_add(app->hitlog, log_event, backend, &dev_copy, safe);
    }
    if(do_alert) pr_worker_alert(w, alert_conf, alert_mode);
    if(changed) pr_worker_signal(w, PR_FLAG_NEW | PR_FLAG_REFRESH);
    if(link_changed) pr_worker_signal(w, PR_FLAG_LINK | PR_FLAG_REFRESH);
}

/* Companion firmware / demo: one checksummed protocol line. */
static void pr_worker_handle_line(PrWorker* w, const char* line, uint32_t now) {
    PrApp* app = w->app;
    PrMessage msg;
    if(!pr_protocol_parse_line(line, &msg)) {
        pr_lock(app);
        app->link.lines_bad++;
        pr_unlock(app);
        return;
    }
    pr_worker_touch_link(w, now);
    pr_worker_ingest(w, &msg, now);
}

/* Marauder: one human-readable output line. */
static void pr_worker_handle_mrd_line(PrWorker* w, const char* line, uint32_t now) {
    PrApp* app = w->app;
    PrMessage msg;
    memset(&msg, 0, sizeof(msg));
    PrMrdLineResult r = pr_marauder_parse_line(&w->mrd_parser, line, w->mrd_sched.step, &msg);

    pr_worker_touch_link(w, now);

    if(r == PrMrdLineMessage) {
        pr_worker_ingest(w, &msg, now);
    } else if(r == PrMrdLineInfo) {
        const PrMarauderInfo* info = &w->mrd_parser.info;
        pr_lock(app);
        PrLinkState* link = &app->link;
        link->hello = true;
        strlcpy(link->fw, info->version_str[0] ? info->version_str : "?", sizeof(link->fw));
        strlcpy(link->chip, "Marauder", sizeof(link->chip));
        strlcpy(link->caps, info->bt_unsupported ? "W" : "WB", sizeof(link->caps));
        strlcpy(link->mrd_hw, info->hardware, sizeof(link->mrd_hw));
        pr_worker_set_caps_locked(w, link, pr_caps_marauder(info, w->ble_confirmed));
        pr_unlock(app);
        pr_worker_signal(w, PR_FLAG_LINK | PR_FLAG_REFRESH);
    } else {
        return;
    }
    if(r == PrMrdLineMessage && msg.type == PrMsgBle && !w->ble_confirmed) {
        w->ble_confirmed = true;
        pr_worker_caps_refresh(w);
    }
}

/* once per loop pass: link timeout + expiry + periodic refresh */
static void pr_worker_housekeeping(PrWorker* w, uint32_t now, uint32_t* last_second) {
    PrApp* app = w->app;
    if(now - *last_second < 1000) return;
    *last_second = now;

    bool link_changed = false;
    pr_lock(app);
    if(!w->demo) {
        uint32_t timeout = (w->mrd && app->link.hello) ? PR_LINK_TIMEOUT_MRD_MS :
                                                         PR_LINK_TIMEOUT_MS;
        bool up = app->link.has_rx && (now - app->link.last_rx_tick) < timeout;
        if(up != app->link.up) {
            app->link.up = up;
            link_changed = true;
        }
    }
    pr_tracker_expire(app->tracker, now);
    pr_unlock(app);

    pr_hitlog_tick(app->hitlog); /* own mutex + file I/O: tracker mutex is released */
    pr_worker_caps_refresh(w);
    pr_worker_signal(w, PR_FLAG_REFRESH | (link_changed ? PR_FLAG_LINK : 0));
}

/* ---- Marauder thread body ---- */

/* Runs until stop / no reply / UART failure; always closes the UART before returning. */
static void pr_worker_run_marauder(PrWorker* w, uint32_t* last_second) {
    PrApp* app = w->app;

    pr_marauder_parser_init(&w->mrd_parser);
    PrMarauderSchedConfig cfg;
    pr_marauder_sched_default_config(
        &cfg, w->scan_mode != PrScanWifi, w->scan_mode != PrScanBle);
    pr_marauder_sched_init(&w->mrd_sched, &cfg);

    pr_lock(app);
    app->link.marauder = true;
    pr_unlock(app);

    if(!pr_worker_uart_open(w)) {
        pr_worker_uart_close(w);
        w->uart_failed = true;
        return;
    }

    /* A board that was just powered by us needs a moment to boot (stop stays responsive). */
    if(w->otg_by_us) {
        for(uint8_t i = 0; i < 24 && !w->stop; i++) furi_delay_ms(50);
    }

    uint32_t start = furi_get_tick();
    bool got_line = false;
    PrMrdStep shown_step = PrMrdStepNone;
    uint8_t buf[64];
    char cmd[24];

    while(!w->stop) {
        uint32_t now = furi_get_tick();

        /* the only transmit path: the allowlisted scheduler */
        size_t n = pr_marauder_sched_tick(&w->mrd_sched, &w->mrd_parser.info, now, cmd, sizeof(cmd));
        if(n) pr_worker_mrd_send(w, cmd, n);

        PrMrdStep step = (w->mrd_sched.phase == PrMrdPhaseRun || w->mrd_sched.phase == PrMrdPhaseSettle) ?
                             w->mrd_sched.step :
                             PrMrdStepNone;
        if(step != shown_step) {
            shown_step = step;
            pr_lock(app);
            app->link.step = step;
            pr_unlock(app);
            pr_worker_signal(w, PR_FLAG_LINK | PR_FLAG_REFRESH);
        }

        /* a sniffbt step that ran >= 2 s without "Bluetooth not supported" proves BLE */
        if(!w->ble_confirmed && w->mrd_sched.phase == PrMrdPhaseRun &&
           (w->mrd_sched.step == PrMrdStepBle || w->mrd_sched.step == PrMrdStepMeta ||
            w->mrd_sched.step == PrMrdStepFlock) &&
           !w->mrd_parser.info.bt_unsupported &&
           (uint32_t)(now - w->mrd_sched.phase_start_ms) >= PR_BLE_CONFIRM_MS) {
            w->ble_confirmed = true;
            pr_worker_caps_refresh(w);
        }

        size_t got = furi_stream_buffer_receive(w->rx_stream, buf, sizeof(buf), 50);
        for(size_t i = 0; i < got; i++) {
            const char* line;
            if(pr_line_assembler_feed(&w->assembler, (char)buf[i], &line)) {
                got_line = true;
                pr_worker_handle_mrd_line(w, line, furi_get_tick());
            }
        }
        now = furi_get_tick();
        pr_worker_housekeeping(w, now, last_second);

        if(!got_line && (now - start) >= PR_MRD_NO_REPLY_MS) {
            w->no_reply = true;
            break;
        }
    }
    pr_worker_uart_close(w);
}

/* ---- thread ---- */

static int32_t pr_worker_thread(void* context) {
    PrWorker* w = context;
    PrApp* app = w->app;
    uint32_t last_second = furi_get_tick();

    pr_line_assembler_reset(&w->assembler);

    if(w->demo) {
        w->demo_gen = pr_demo_alloc();
        pr_lock(app);
        app->link.demo = true;
        app->link.up = true;
        app->link.hello = true;
        app->link.has_rx = true;
        strlcpy(app->link.caps, "WB", sizeof(app->link.caps));
        strlcpy(app->link.chip, "Demo", sizeof(app->link.chip));
        strlcpy(app->link.fw, "demo", sizeof(app->link.fw));
        pr_worker_set_caps_locked(w, &app->link, pr_caps_demo());
        pr_unlock(app);
        pr_worker_signal(w, PR_FLAG_LINK | PR_FLAG_REFRESH);

        char line[PR_LINE_MAX + 1];
        while(!w->stop) {
            uint32_t now = furi_get_tick();
            while(!w->stop && pr_demo_next(w->demo_gen, now, line, sizeof(line))) {
                pr_worker_handle_line(w, line, now);
            }
            pr_worker_housekeeping(w, now, &last_second);
            furi_delay_ms(50);
        }
        pr_demo_free(w->demo_gen);
        w->demo_gen = NULL;
    } else if(w->mrd) {
        pr_worker_run_marauder(w, &last_second);
        if(w->no_reply) {
            pr_worker_fail(w, PrErrNoMarauder);
            return 0;
        }
        if(w->uart_failed) {
            pr_worker_fail(w, PrErrUartBusy);
            return 0;
        }
    } else {
        if(!pr_worker_uart_open(w)) {
            pr_worker_uart_close(w);
            pr_worker_fail(w, PrErrUartBusy);
            return 0;
        }

        uint32_t last_ping = 0;
        bool ping_started = false;
        uint8_t buf[64];
        while(!w->stop) {
            uint32_t now = furi_get_tick();

            bool hello;
            pr_lock(app);
            hello = app->link.hello;
            pr_unlock(app);
            if(!hello && (!ping_started || now - last_ping >= PR_PING_PERIOD_MS)) {
                ping_started = true;
                last_ping = now;
                pr_worker_send_command(w, "PING", NULL);
            }

            size_t n = furi_stream_buffer_receive(w->rx_stream, buf, sizeof(buf), 50);
            for(size_t i = 0; i < n; i++) {
                const char* line;
                if(pr_line_assembler_feed(&w->assembler, (char)buf[i], &line)) {
                    pr_worker_handle_line(w, line, furi_get_tick());
                }
            }
            pr_worker_housekeeping(w, furi_get_tick(), &last_second);
        }
        pr_worker_uart_close(w);
    }

    pr_lock(app);
    app->link.running = false;
    app->link.up = false;
    pr_unlock(app);
    return 0;
}

/* ---- public ---- */

PrWorker* pr_worker_alloc(PrApp* app) {
    PrWorker* w = malloc(sizeof(PrWorker));
    memset(w, 0, sizeof(PrWorker));
    w->app = app;
    w->thread = furi_thread_alloc_ex("PrWorker", 4 * 1024, pr_worker_thread, w);
    return w;
}

void pr_worker_free(PrWorker* w) {
    furi_check(w);
    pr_worker_stop(w);
    furi_thread_free(w->thread);
    free(w);
}

void pr_worker_start(PrWorker* w) {
    furi_check(w);
    if(w->started) return;
    PrApp* app = w->app;
    pr_lock(app);
    w->demo = app->settings.backend == PrBackendDemo;
    w->mrd = app->settings.backend == PrBackendMarauder;
    w->otg_5v = app->settings.otg_5v;
    w->scan_mode = app->settings.scan_mode;
    w->uart = app->settings.uart;
    app->link.running = true;
    pr_unlock(app);
    w->stop = false;
    w->started = true;
    furi_thread_start(w->thread);
}

void pr_worker_stop(PrWorker* w) {
    furi_check(w);
    if(!w->started) return;
    w->stop = true;
    furi_thread_join(w->thread);
    w->started = false;
}
