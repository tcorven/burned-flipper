/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 T. Corven
 */
#include "../privacy_radar_i.h"

#define BT_NOTICE_MS 5000

static void scan_right_cb(void* context) {
    PrApp* app = context;
    view_dispatcher_send_custom_event(app->view_dispatcher, PrEventOpenRadioStatus);
}

static void scan_ok_cb(void* context) {
    PrApp* app = context;
    view_dispatcher_send_custom_event(app->view_dispatcher, PrEventOpenDetections);
}

/* Copy what the radar view needs under the lock, then hand it to the view. */
static void scan_update_view(PrApp* app) {
    PrRadarSnapshot snap;
    memset(&snap, 0, sizeof(snap));
    char caps[8];
    bool demo, up, marauder, hello;
    PrMrdStep step;
    char fw[12];
    PrCaps pcaps;
    bool bt_notice;
    bool session;
    uint8_t scan_mode;

    pr_lock(app);
    for(uint8_t c = PrCatBodycam; c < PrCatCount; c++) {
        size_t n = pr_tracker_count(app->tracker, (PrCategory)c);
        snap.counts[c] = n > 99 ? 99 : (uint8_t)n;
    }
    const PrDevice* top = pr_tracker_top(app->tracker);
    if(top) {
        snap.has_top = true;
        snap.top_cat = top->category;
        snap.top_conf = top->confidence;
        snap.top_rssi = top->rssi_last;
        snap.top_rssi_known = top->rssi_known;
        strlcpy(snap.top_label, top->label, sizeof(snap.top_label));
    }
    snap.msgs_total = app->tracker->msgs_total;
    snap.msgs_matched = app->tracker->msgs_matched;
    snap.safe = app->settings.safe_mode;
    demo = app->link.demo;
    up = app->link.up;
    marauder = app->link.marauder;
    hello = app->link.hello;
    step = app->link.step;
    strlcpy(fw, app->link.fw, sizeof(fw));
    strlcpy(caps, app->link.caps, sizeof(caps));
    pcaps = app->link.pcaps;
    session = app->link.session;
    scan_mode = app->link.scan_mode;
    bt_notice = app->link.bt_notice;
    app->link.bt_notice = false; /* one-shot */
    pr_unlock(app);

    /* Radio availability. The sigdb is not modified while a scan runs, so it can be read
     * here without the mutex. */
    PrCapMask off = pr_caps_off_mask(scan_mode != PrScanBle, scan_mode != PrScanWifi);
    static const PrCapMask radio_bits[3] = {PR_CAP_WIFI, PR_CAP_BLE, PR_CAP_RID};
    bool any_radio = false;
    for(uint8_t i = 0; i < 3; i++) {
        PrCapState st = pr_caps_state(pcaps, off, radio_bits[i]);
        snap.radio[i] = (uint8_t)st;
        if(st == PrCapStateYes || st == PrCapStateUnknown) any_radio = true;
    }
    for(uint8_t c = PrCatBodycam; c < PrCatCount; c++) {
        bool unsure = false;
        snap.cover[c] = (uint8_t)pr_caps_coverage(&app->sigdb, (PrCategory)c, pcaps, off, &unsure);
        snap.uncertain[c] = unsure;
    }
    uint32_t now = furi_get_tick();
    if(bt_notice) {
        uint32_t deadline = now + BT_NOTICE_MS;
        scene_manager_set_scene_state(app->scene_manager, PrSceneIdScan, deadline ? deadline : 1);
    }
    uint32_t until = scene_manager_get_scene_state(app->scene_manager, PrSceneIdScan);
    if(session && !any_radio) {
        snap.footer = PrFooterNothing;
    } else if(until && (int32_t)(until - now) > 0) {
        snap.footer = PrFooterNoBt;
    }

    snap.link_up = up;
    if(demo) {
        strlcpy(snap.link_text, "DEMO", sizeof(snap.link_text));
    } else if(!up) {
        strlcpy(snap.link_text, "NO ESP", sizeof(snap.link_text));
    } else if(marauder) {
        /* "MRD v1.14" (patch level dropped to fit) or "MRD ?" before the banner */
        char ver[8] = "?";
        if(hello && fw[0] && fw[0] != '?') {
            const char* dot = strchr(fw, '.');
            const char* dot2 = dot ? strchr(dot + 1, '.') : NULL;
            size_t len = dot2 ? (size_t)(dot2 - fw) : strlen(fw);
            if(len > sizeof(ver) - 1) len = sizeof(ver) - 1;
            memcpy(ver, fw, len);
            ver[len] = '\0';
        }
        snprintf(snap.link_text, sizeof(snap.link_text), "MRD %s", ver);
        if(step != PrMrdStepNone) {
            strlcpy(snap.step_text, pr_marauder_step_label(step), sizeof(snap.step_text));
            /* labels are padded to 4 chars ("BLE ") */
            for(size_t i = strlen(snap.step_text); i > 0 && snap.step_text[i - 1] == ' '; i--) {
                snap.step_text[i - 1] = '\0';
            }
        }
    } else {
        snprintf(snap.link_text, sizeof(snap.link_text), "ESP OK %s", caps);
    }
    pr_radar_view_set_snapshot(app->radar, &snap);
}

void privacy_radar_scene_scan_on_enter(void* context) {
    PrApp* app = context;
    pr_radar_view_set_ok_callback(app->radar, scan_ok_cb, app);
    pr_radar_view_set_right_callback(app->radar, scan_right_cb, app);
    if(!app->worker) {
        scene_manager_set_scene_state(app->scene_manager, PrSceneIdScan, 0); /* new scan */
    }
    pr_app_scan_start(app); /* no-op when returning from the detections list */
    scan_update_view(app);
    view_dispatcher_switch_to_view(app->view_dispatcher, PrViewRadar);
}

bool privacy_radar_scene_scan_on_event(void* context, SceneManagerEvent event) {
    PrApp* app = context;
    if(event.type == SceneManagerEventTypeCustom) {
        if(event.event == PrEventOpenDetections) {
            scene_manager_next_scene(app->scene_manager, PrSceneIdDetections);
            return true;
        }
        if(event.event == PrEventOpenRadioStatus) {
            scene_manager_next_scene(app->scene_manager, PrSceneIdRadioStatus);
            return true;
        }
        if(event.event == PrEventRefresh) {
            uint32_t flags = app->event_flags;
            if(flags & PR_FLAG_ERROR) {
                pr_app_scan_stop(app);
                scene_manager_next_scene(app->scene_manager, PrSceneIdError);
                return true;
            }
            scan_update_view(app);
            return true;
        }
    } else if(event.type == SceneManagerEventTypeBack) {
        /* leaving the scan: stop radios; the scene manager then pops back to Start */
        pr_app_scan_stop(app);
        return false;
    }
    return false;
}

void privacy_radar_scene_scan_on_exit(void* context) {
    PrApp* app = context;
    pr_radar_view_set_ok_callback(app->radar, NULL, NULL);
    pr_radar_view_set_right_callback(app->radar, NULL, NULL);
}
