/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 T. Corven
 *
 * Additional permission under GNU GPL version 3 section 7:
 * see esp32_companion/LICENSE-EXCEPTION.md
 */
/*
 * Burned - ESP32 companion firmware  (RECEIVE-ONLY, educational)
 *
 * Passively listens to Bluetooth LE advertisements and 2.4 GHz Wi-Fi frames
 * and streams compact text lines ("$PR,BLE,...*HH") over UART to the Flipper
 * Zero app, which does the classification (see DESIGN.md section 3).
 *
 *   - BLE is scanned PASSIVELY (no scan requests are ever sent).
 *   - Wi-Fi is used in promiscuous RECEIVE mode only. This sketch never
 *     transmits a frame, never sends probe requests (no esp_wifi_scan_start),
 *     never connects to a network, never deauthenticates, never injects.
 *
 * Tested API targets: arduino-esp32 core 3.3.x and 4.0.x (Espressif).
 * The BLE library API differs between those, so ALL BLE code is confined to
 * the small "BLE adapter" section below.
 *
 * Files: config.h (your settings), pr_esp_parse.* (pure C++ parsers, unit
 * tested on a PC), this file (hardware glue).
 */
#include <Arduino.h>
#include <esp_arduino_version.h>
#include <WiFi.h>
#include <esp_wifi.h>

#include "config.h"
#include "pr_esp_parse.h"

/* ---------------------------------------------------------------------------
 * Is BLE available on this chip / build?  ESP32-S2 has no Bluetooth, so it
 * runs Wi-Fi only (caps "W"). Newer chips (C3/C5/C6/S3, classic ESP32) have it.
 * ------------------------------------------------------------------------- */
#if !defined(PR_DISABLE_BLE) &&                                                              \
    ((defined(CONFIG_BT_ENABLED) && (defined(CONFIG_BLUEDROID_ENABLED) || defined(CONFIG_NIMBLE_ENABLED))) || \
     defined(SOC_BLE_SUPPORTED))
#define PR_HAVE_BLE 1
#else
#define PR_HAVE_BLE 0
#endif

#if PR_HAVE_BLE
#if ESP_ARDUINO_VERSION_MAJOR >= 4
#include <BLE.h> /* core 4.x: rewritten BLE library */
#else
#include <BLEDevice.h> /* core 3.x */
#include <BLEScan.h>
#include <BLEAdvertisedDevice.h>
#endif
#endif

/* Chip name for the HELLO line (max 11 chars for the Flipper). */
#if defined(CONFIG_IDF_TARGET_ESP32S3)
#define PR_CHIP "ESP32-S3"
#elif defined(CONFIG_IDF_TARGET_ESP32S2)
#define PR_CHIP "ESP32-S2"
#elif defined(CONFIG_IDF_TARGET_ESP32C3)
#define PR_CHIP "ESP32-C3"
#elif defined(CONFIG_IDF_TARGET_ESP32C5)
#define PR_CHIP "ESP32-C5"
#elif defined(CONFIG_IDF_TARGET_ESP32C6)
#define PR_CHIP "ESP32-C6"
#elif defined(CONFIG_IDF_TARGET_ESP32)
#define PR_CHIP "ESP32"
#else
#define PR_CHIP "ESP32-X"
#endif

#if PR_HAVE_BLE
#define PR_CAPS "WB"
#else
#define PR_CAPS "W"
#endif

/* ---------------------------------------------------------------------------
 * Event queue: radio callbacks -> loop(). Fixed-size items, never blocks.
 * ------------------------------------------------------------------------- */
enum PrEvKind : uint8_t { EV_BLE = 1, EV_WAP, EV_STA, EV_RID };

struct PrEvent {
    uint8_t kind;
    union {
        BleEvent ble;
        WapEvent wap;
        StaEvent sta;
        RidEvent rid;
    };
};

static QueueHandle_t g_queue = nullptr;
static volatile uint32_t g_ble_seen = 0;   /* adverts seen                  */
static volatile uint32_t g_wifi_seen = 0;  /* mgmt+data frames seen         */
static volatile uint32_t g_drop_ble = 0;   /* lines dropped: queue full     */
static volatile uint32_t g_drop_wifi = 0;

/* Non-blocking push (timeout 0). Safe to call from the Wi-Fi / BT tasks. */
static void pr_push(const PrEvent& e, volatile uint32_t& drop_counter) {
    if(g_queue == nullptr || xQueueSend(g_queue, &e, 0) != pdTRUE) drop_counter = drop_counter + 1;
}

/* ---------------------------------------------------------------------------
 * Wi-Fi: promiscuous RECEIVE only
 * ------------------------------------------------------------------------- */
static volatile uint8_t g_chan = PR_WIFI_CH_MIN;
static bool g_promisc_on = false;

/*
 * Called by the Wi-Fi driver for every captured frame (in the Wi-Fi task).
 * Keep it SHORT: no Serial, no heap allocation, no blocking. We parse with the
 * pure C++ parser and push compact events to the queue with timeout 0.
 * (Not placed in IRAM: the parser lives in flash, which is fine because we
 * never run with the flash cache disabled.)
 */
static void pr_wifi_rx_cb(void* buf, wifi_promiscuous_pkt_type_t type) {
    if(buf == nullptr) return;
    if(type != WIFI_PKT_MGMT && type != WIFI_PKT_DATA) return;
    const wifi_promiscuous_pkt_t* ppkt = (const wifi_promiscuous_pkt_t*)buf;

    uint32_t sig = ppkt->rx_ctrl.sig_len; /* includes the 4-byte FCS */
    if(sig <= 4) return;
    size_t len = sig - 4; /* strip FCS */
    /* The driver may hand us only the start of data frames; the STA parser
     * only needs the first 16 bytes, so never trust more than 24 there. */
    if(type == WIFI_PKT_DATA && len > 24) len = 24;
    if(len > 2346) len = 2346;

    g_wifi_seen = g_wifi_seen + 1;

    int8_t rssi = (int8_t)ppkt->rx_ctrl.rssi;
    uint8_t ch = (uint8_t)ppkt->rx_ctrl.channel;
    if(ch == 0) ch = g_chan;

    static WifiParseResult res; /* static: only ever used from this one task */
    if(!pr_parse_wifi_frame(ppkt->payload, len, rssi, ch, &res)) return;

    PrEvent ev;
    if(res.has_wap) {
        ev.kind = EV_WAP;
        ev.wap = res.wap;
        pr_push(ev, g_drop_wifi);
    }
    if(res.has_sta) {
        ev.kind = EV_STA;
        ev.sta = res.sta;
        pr_push(ev, g_drop_wifi);
    }
    if(res.has_rid) {
        ev.kind = EV_RID;
        ev.rid = res.rid;
        pr_push(ev, g_drop_wifi);
    }
}

static void pr_wifi_set_channel(uint8_t ch) {
    g_chan = ch;
    /* WIFI_SECOND_CHAN_NONE = plain 20 MHz channel. */
    esp_wifi_set_channel(ch, WIFI_SECOND_CHAN_NONE);
}

static void pr_wifi_start_rx(void) {
    if(g_promisc_on) return;
    esp_wifi_set_promiscuous_rx_cb(&pr_wifi_rx_cb);
    wifi_promiscuous_filter_t filt;
    filt.filter_mask = WIFI_PROMIS_FILTER_MASK_MGMT | WIFI_PROMIS_FILTER_MASK_DATA;
    esp_wifi_set_promiscuous_filter(&filt);
    esp_wifi_set_promiscuous(true);
    g_promisc_on = true;
}

static void pr_wifi_stop_rx(void) {
    if(!g_promisc_on) return;
    esp_wifi_set_promiscuous(false);
    g_promisc_on = false;
}

static void pr_wifi_begin(void) {
    /* STA mode, NOT connected: the radio is only used to listen. */
    WiFi.mode(WIFI_STA);
    WiFi.disconnect();
}

/* ---------------------------------------------------------------------------
 * BLE adapter: passive scanning. The only place that knows which core
 * version is in use. Provides:
 *     pr_ble_begin()            init the BLE stack once
 *     pr_ble_start_window(ms)   start a passive scan, returns immediately
 *     pr_ble_stop()             stop scan + free stored results
 * All adverts go to pr_on_ble_advert() with the address in DISPLAY order
 * (most significant byte first, as in AA:BB:CC:DD:EE:FF).
 * ------------------------------------------------------------------------- */
#if PR_HAVE_BLE

/* Common handler, runs in the BLE host task: parse + queue. */
static void pr_on_ble_advert(const uint8_t mac_msb[6], bool is_random, int rssi,
                             const uint8_t* payload, size_t payload_len) {
    if(payload == nullptr) return;
    g_ble_seen = g_ble_seen + 1;
    PrEvent ev;
    ev.kind = EV_BLE;
    if(!pr_parse_ble_adv(payload, payload_len, &ev.ble)) return;
    memcpy(ev.ble.mac, mac_msb, 6);
    ev.ble.rssi = (int8_t)rssi;
    ev.ble.random_addr = is_random;
    pr_push(ev, g_drop_ble);
}

#if ESP_ARDUINO_VERSION_MAJOR >= 4
/* ---- core 4.x: BLE.h, value-type BLEScan handle, std::function callback ---- */
static BLEScan g_scan; /* keep the handle alive (global) */
static bool g_scan_ok = false;

static bool pr_ble_begin(void) {
    BTStatus st = BLE.begin(""); /* `if(!st)` means failure */
    if(!st) return false;
    g_scan = BLE.getScan();
    if(!g_scan) return false;
    g_scan.setActiveScan(false);       /* PASSIVE: never sends scan requests */
    g_scan.setFilterDuplicates(false); /* we dedup ourselves, RSSI/RID updates matter */
    g_scan.onResult([](const BLEAdvertisedDevice& d) {
        BTAddress addr = d.getAddress(); /* keep the object alive while we use data() */
        const uint8_t* a = addr.data(); /* 6 bytes, LSB first */
        uint8_t mac[6];
        for(int i = 0; i < 6; i++) mac[i] = a[5 - i];
        int t = (int)d.getAddressType(); /* Public=0 Random=1 PublicID=2 RandomID=3 */
        pr_on_ble_advert(mac, (t == 1 || t == 3), d.getRSSI(), d.getPayload(),
                         d.getPayloadLength());
    });
    g_scan_ok = true;
    return true;
}

static void pr_ble_start_window(uint32_t ms) {
    if(!g_scan_ok) return;
    g_scan.start(ms, false); /* async; duration in ms; do not keep old results */
}

static void pr_ble_stop(void) {
    if(!g_scan_ok) return;
    if(g_scan.isScanning()) g_scan.stop();
    g_scan.clearResults();
}

#else
/* ---- core 3.x: BLEDevice / BLEScan / BLEAdvertisedDeviceCallbacks ---- */
static BLEScan* g_scan = nullptr;
static bool g_scan_ok = false;

class PrBleCallbacks : public BLEAdvertisedDeviceCallbacks {
    void onResult(BLEAdvertisedDevice d) override {
        /* getNative() points to esp_bd_addr_t, already MSB first. */
        BLEAddress addr = d.getAddress(); /* keep alive: getNative() points inside it */
        const uint8_t* a = (const uint8_t*)addr.getNative();
        int t = (int)d.getAddressType(); /* 0 = public; 1 = random; 2/3 = resolvable IDs */
        pr_on_ble_advert(a, t != 0, d.getRSSI(), d.getPayload(), d.getPayloadLength());
    }
};
static PrBleCallbacks g_ble_cb;

static void pr_ble_scan_done(BLEScanResults) { /* we stop windows ourselves */
}

static bool pr_ble_begin(void) {
    BLEDevice::init("");
    g_scan = BLEDevice::getScan();
    if(g_scan == nullptr) return false;
    /* wantDuplicates=true: repeated adverts give fresh RSSI / Remote ID updates. */
    g_scan->setAdvertisedDeviceCallbacks(&g_ble_cb, true, true);
    g_scan->setActiveScan(false); /* PASSIVE: never sends scan requests */
    g_scan->setInterval(100);
    g_scan->setWindow(99);
    g_scan_ok = true;
    return true;
}

static void pr_ble_start_window(uint32_t ms) {
    if(!g_scan_ok) return;
    /* Non-blocking overload: start(seconds, completeCallback, is_continue).
     * (The other overload start(seconds, bool) BLOCKS and returns
     * BLEScanResults* in 3.x - not used.) We add 1 s of margin; loop() stops
     * the window itself after `ms`. */
    g_scan->start((ms + 999) / 1000 + 1, pr_ble_scan_done, false);
}

static void pr_ble_stop(void) {
    if(!g_scan_ok) return;
    g_scan->stop();
    g_scan->clearResults(); /* free the stored device list */
}
#endif /* core version */

#else /* !PR_HAVE_BLE */
static bool pr_ble_begin(void) {
    return false;
}
static void pr_ble_start_window(uint32_t) {
}
static void pr_ble_stop(void) {
}
#endif /* PR_HAVE_BLE */

/* ---------------------------------------------------------------------------
 * Scheduler
 *   mode 'A': BLE window -> stop -> Wi-Fi sweep ch 1..13 -> repeat
 *   mode 'B': BLE only (window restarted every PR_BLE_WINDOW_MS to free memory)
 *   mode 'W': Wi-Fi only, hopping forever
 *   mode 0  : stopped / idle (both radios listening disabled)
 * BLE and Wi-Fi share one radio, so in mode A they take turns.
 * ------------------------------------------------------------------------- */
enum Phase { PH_IDLE, PH_BLE, PH_WIFI };

static char g_mode = 0;
static Phase g_phase = PH_IDLE;
static uint32_t g_phase_start = 0;
static uint32_t g_chan_start = 0;
static bool g_ble_ready = false;

static void enter_ble(uint32_t now) {
    g_phase = PH_BLE;
    g_phase_start = now;
    pr_ble_start_window(PR_BLE_WINDOW_MS);
}

static void leave_ble(void) {
    pr_ble_stop();
    g_phase = PH_IDLE;
}

static void enter_wifi(uint32_t now) {
    g_phase = PH_WIFI;
    g_chan_start = now;
    pr_wifi_set_channel(PR_WIFI_CH_MIN);
    pr_wifi_start_rx();
}

static void leave_wifi(void) {
    pr_wifi_stop_rx();
    g_phase = PH_IDLE;
}

static void apply_mode(char m, uint32_t now) {
    if(g_phase == PH_BLE) leave_ble();
    if(g_phase == PH_WIFI) leave_wifi();
    g_mode = 0;
    g_phase = PH_IDLE;
    if(m == 0) return; /* STOP */
    if(!g_ble_ready) {
        if(m == 'B') return; /* BLE-only requested but no BLE: stay idle */
        m = 'W';             /* 'A' degrades to Wi-Fi only */
    }
    g_mode = m;
    if(m == 'W') enter_wifi(now);
    else enter_ble(now);
}

static void scheduler_tick(uint32_t now) {
    switch(g_phase) {
    case PH_BLE:
        if(now - g_phase_start >= PR_BLE_WINDOW_MS) {
            leave_ble();
            if(g_mode == 'A') enter_wifi(now);
            else enter_ble(now); /* mode B: next window */
        }
        break;
    case PH_WIFI:
        if(now - g_chan_start >= PR_WIFI_DWELL_MS) {
            g_chan_start = now;
            uint8_t next = g_chan + 1;
            if(next > PR_WIFI_CH_MAX) {
                if(g_mode == 'A') {
                    leave_wifi();
                    enter_ble(now);
                    break;
                }
                next = PR_WIFI_CH_MIN; /* mode W: wrap */
            }
            pr_wifi_set_channel(next);
        }
        break;
    default: break;
    }
}

/* ---------------------------------------------------------------------------
 * UART output / commands
 * ------------------------------------------------------------------------- */
static PrDedup g_dedup(PR_DEDUP_MS);
static char g_line[PR_E_LINE_MAX + 2];

static void send_line(size_t n) {
    if(n > 0) PR_UART.write((const uint8_t*)g_line, n);
}

static void send_hello(void) {
    send_line(pr_fmt_hello(g_line, sizeof(g_line), PR_FW_VERSION, PR_CHIP, PR_CAPS));
}

static void emit_rid(const RidEvent& r, uint32_t now) {
    PrDedupKey k;
    memcpy(k.mac, r.mac, 6);
    k.type = PR_LT_RID;
    if(g_dedup.shouldEmit(k, now)) send_line(pr_fmt_rid(g_line, sizeof(g_line), r));
}

static void handle_event(const PrEvent& e, uint32_t now) {
    PrDedupKey k;
    switch(e.kind) {
    case EV_BLE:
        memcpy(k.mac, e.ble.mac, 6);
        k.type = PR_LT_BLE;
        if(g_dedup.shouldEmit(k, now)) send_line(pr_fmt_ble(g_line, sizeof(g_line), e.ble));
        if(e.ble.has_rid) {
            RidEvent r;
            memcpy(r.mac, e.ble.mac, 6);
            r.rssi = e.ble.rssi;
            r.transport = 'B';
            r.rid = e.ble.rid;
            emit_rid(r, now);
        }
        break;
    case EV_WAP:
        memcpy(k.mac, e.wap.bssid, 6);
        k.type = PR_LT_WAP;
        if(g_dedup.shouldEmit(k, now)) send_line(pr_fmt_wap(g_line, sizeof(g_line), e.wap));
        break;
    case EV_STA:
        memcpy(k.mac, e.sta.mac, 6);
        k.type = PR_LT_STA;
        if(g_dedup.shouldEmit(k, now)) send_line(pr_fmt_sta(g_line, sizeof(g_line), e.sta));
        break;
    case EV_RID: emit_rid(e.rid, now); break;
    default: break;
    }
}

static char g_cmd[PR_CMD_BUF];
static size_t g_cmd_len = 0;
static bool g_cmd_overflow = false;

static void handle_command(const char* line, uint32_t now) {
    PrCommand c;
    if(!pr_parse_command(line, &c)) return;
    switch(c.type) {
    case PR_CMD_START: apply_mode(c.mode, now); break;
    case PR_CMD_STOP: apply_mode(0, now); break;
    case PR_CMD_PING: send_hello(); break;
    default: break;
    }
}

static void poll_uart(uint32_t now) {
    while(PR_UART.available() > 0) {
        int c = PR_UART.read();
        if(c < 0) break;
        if(c == '\n') {
            if(!g_cmd_overflow && g_cmd_len > 0) {
                g_cmd[g_cmd_len] = '\0';
                handle_command(g_cmd, now);
            }
            g_cmd_len = 0;
            g_cmd_overflow = false;
        } else if(c != '\r') {
            if(g_cmd_len + 1 < sizeof(g_cmd)) g_cmd[g_cmd_len++] = (char)c;
            else g_cmd_overflow = true;
        }
    }
}

/* ---------------------------------------------------------------------------
 * Arduino entry points
 * ------------------------------------------------------------------------- */
static uint32_t g_last_stat = 0;

void setup() {
#ifdef PR_USE_SERIAL1
    PR_UART.begin(PR_BAUD, SERIAL_8N1, PR_UART_RX_PIN, PR_UART_TX_PIN);
#else
    PR_UART.begin(PR_BAUD);
#endif

    g_queue = xQueueCreate(PR_QUEUE_LEN, sizeof(PrEvent));

    g_ble_ready = pr_ble_begin();
    pr_wifi_begin();

    send_hello();
    uint32_t now = millis();
    g_last_stat = now;
    apply_mode(g_ble_ready ? 'A' : 'W', now); /* auto-start (DESIGN.md section 3) */
}

void loop() {
    uint32_t now = millis();

    poll_uart(now);
    scheduler_tick(now);

    PrEvent ev;
    for(int i = 0; i < PR_MAX_EVENTS_PER_LOOP; i++) {
        if(g_queue == nullptr || xQueueReceive(g_queue, &ev, 0) != pdTRUE) break;
        handle_event(ev, now);
    }

    if(now - g_last_stat >= PR_STAT_MS) {
        g_last_stat = now;
        send_line(pr_fmt_stat(g_line, sizeof(g_line), now / 1000, g_ble_seen, g_wifi_seen,
                              g_drop_ble + g_drop_wifi));
    }
    delay(2); /* yield to the radio tasks */
}
