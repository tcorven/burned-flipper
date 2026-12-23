/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 T. Corven
 */
#include "../privacy_radar_i.h"

/*
 * Radio status (DESIGN.md section 10): what the active backend can observe, refreshed
 * once per second while a scan runs, and what each category can therefore detect.
 */

static const char* const cat_labels[PrCatCount] = {
    "", "Body cam", "Glasses", "MDT/vehicle", "Drone", "Hidden cam", "ALPR"};

static const char* state_text(PrCapState st, bool running) {
    switch(st) {
    case PrCapStateYes:
        return "Available";
    case PrCapStateNo:
        return "Unavailable";
    case PrCapStateOff:
        return "Off (Scan mode)";
    default:
        return running ? "Detecting..." : "Unknown";
    }
}

static const char* cover_text(PrCoverage c) {
    switch(c) {
    case PrCoverFull:
        return "yes";
    case PrCoverPartial:
        return "partial";
    default:
        return "no";
    }
}

/* One line for a radio, with reason lines for an unavailable one. */
static void add_radio(FuriString* t, const char* name, PrCapState st, bool running) {
    furi_string_cat_printf(t, "%s: %s\n", name, state_text(st, running));
}

/* "BLE IDs/UUIDs"-style detail capability: not reported by the backend. */
static void add_detail(
    FuriString* t,
    const char* name,
    PrCapState st,
    bool running,
    const char* not_reported_by) {
    if(st == PrCapStateNo) {
        furi_string_cat_printf(t, "%s: not reported\n by %s\n", name, not_reported_by);
    } else {
        add_radio(t, name, st, running);
    }
}

static void build_text(PrApp* app, FuriString* t) {
    PrCapsView v;
    pr_app_caps_view(app, &v);
    furi_string_reset(t);

    if(!v.session) {
        furi_string_set_str(t, "Start a scan to detect radios.\n");
        return;
    }
    if(!v.running) furi_string_cat_str(t, "Last scan (stopped)\n");

    const char* backend_name = v.demo ? "Demo" : v.marauder ? "Marauder" : "Burned FW";
    furi_string_cat_printf(t, "Backend: %s", backend_name);
    if(!v.demo && v.fw[0] && v.fw[0] != '?') furi_string_cat_printf(t, " %s", v.fw);
    furi_string_cat_str(t, "\n");
    if(v.marauder && v.hw[0]) {
        furi_string_cat_printf(t, "HW: %s\n", v.hw);
    } else if(!v.marauder && !v.demo && v.chip[0]) {
        furi_string_cat_printf(t, "HW: %s\n", v.chip);
    }

    PrCaps caps = v.caps;
    PrCapMask off = pr_caps_off_mask(v.scan_mode != PrScanBle, v.scan_mode != PrScanWifi);
    PrCapState w = pr_caps_state(caps, off, PR_CAP_WIFI);
    PrCapState b = pr_caps_state(caps, off, PR_CAP_BLE);
    PrCapState r = pr_caps_state(caps, off, PR_CAP_RID);

    add_radio(t, "Wi-Fi", w, v.running);

    add_radio(t, "Bluetooth", b, v.running);
    if(b == PrCapStateNo) {
        furi_string_cat_str(t, " ESP32 has no Bluetooth.\n");
    }
    if(b == PrCapStateNo || b == PrCapStateOff) {
        furi_string_cat_str(
            t, " Flipper's own BT can't scan\n (BLE light stack is\n peripheral-only).\n");
    }

    add_radio(t, "Remote ID", r, v.running);
    if(r == PrCapStateNo && v.marauder) {
        furi_string_cat_str(t, " needs Marauder v1.18+\n");
    }

    const char* by = v.marauder ? "Marauder" : "firmware";
    add_detail(
        t, "BLE IDs/UUIDs", pr_caps_state(caps, off, PR_CAP_BLE_FIELDS), v.running, by);
    add_detail(t, "Beacon IEs", pr_caps_state(caps, off, PR_CAP_WIFI_IE), v.running, by);

    /* what each category can detect; the sigdb is not modified while a scan runs */
    PrCapMask ble_bits = PR_CAP_BLE | PR_CAP_BLE_ADDR | PR_CAP_TAGS | (v.marauder ? 0 : PR_CAP_BLE_FIELDS);
    PrCapMask wifi_bits = PR_CAP_WIFI | (v.marauder ? 0 : PR_CAP_WIFI_IE);
    PrCaps with_ble = {caps.yes | ble_bits, caps.known | ble_bits};
    PrCaps with_wifi = {caps.yes | wifi_bits, caps.known | wifi_bits};

    furi_string_cat_str(t, "-- Can detect --\n");
    for(uint8_t c = PrCatBodycam; c < PrCatCount; c++) {
        bool unsure = false, dummy = false;
        PrCoverage cov = pr_caps_coverage(&app->sigdb, (PrCategory)c, caps, off, &unsure);
        furi_string_cat_printf(t, "%s: %s%s", cat_labels[c], cover_text(cov), unsure ? "?" : "");
        if(cov != PrCoverFull) {
            if((b == PrCapStateNo || b == PrCapStateOff) &&
               pr_caps_coverage(&app->sigdb, (PrCategory)c, with_ble, off & ~ble_bits, &dummy) > cov) {
                furi_string_cat_str(t, b == PrCapStateNo ? " (needs BT)" : " (BT is off)");
            } else if(
                (w == PrCapStateNo || w == PrCapStateOff) &&
                pr_caps_coverage(&app->sigdb, (PrCategory)c, with_wifi, off & ~wifi_bits, &dummy) >
                    cov) {
                furi_string_cat_str(t, w == PrCapStateNo ? " (needs Wi-Fi)" : " (Wi-Fi is off)");
            } else if(v.marauder) {
                /* Marauder never prints BLE company IDs/UUIDs or beacon IEs; the
                 * PR companion firmware does. Say so when that is the gap. */
                PrCapMask raw = PR_CAP_BLE_FIELDS | PR_CAP_WIFI_IE;
                PrCaps with_raw = {caps.yes | raw, caps.known | raw};
                if(pr_caps_coverage(&app->sigdb, (PrCategory)c, with_raw, off, &dummy) > cov) {
                    furi_string_cat_str(t, " (more w/ Burned FW)");
                }
            }
        }
        furi_string_cat_str(t, "\n");
    }
}

/* Rebuild and push to the TextBox only if the text changed (set_text resets scrolling). */
static void radio_status_update(PrApp* app) {
    build_text(app, app->tmp);
    if(strcmp(furi_string_get_cstr(app->tmp), app->text_buf) == 0) return;
    strlcpy(app->text_buf, furi_string_get_cstr(app->tmp), sizeof(app->text_buf));
    text_box_set_text(app->text_box, app->text_buf);
}

void privacy_radar_scene_radio_status_on_enter(void* context) {
    PrApp* app = context;
    text_box_reset(app->text_box);
    text_box_set_font(app->text_box, TextBoxFontText);
    text_box_set_focus(app->text_box, TextBoxFocusStart);
    app->text_buf[0] = '\0';
    radio_status_update(app);
    view_dispatcher_switch_to_view(app->view_dispatcher, PrViewTextBox);
}

bool privacy_radar_scene_radio_status_on_event(void* context, SceneManagerEvent event) {
    PrApp* app = context;
    if(event.type == SceneManagerEventTypeCustom && event.event == PrEventRefresh) {
        if(app->event_flags & PR_FLAG_ERROR) {
            /* the scan scene below cannot see this event any more */
            pr_app_scan_stop(app);
            scene_manager_next_scene(app->scene_manager, PrSceneIdError);
            return true;
        }
        radio_status_update(app);
        return true;
    }
    return false;
}

void privacy_radar_scene_radio_status_on_exit(void* context) {
    PrApp* app = context;
    text_box_reset(app->text_box);
}
