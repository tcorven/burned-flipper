/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 T. Corven
 */
#include "../privacy_radar_i.h"

/* degrees*1e7 -> "-74.0060000" using integer math only */
static void format_e7(int32_t v, char* out, size_t size) {
    int64_t a = v;
    const char* sign = "";
    if(a < 0) {
        sign = "-";
        a = -a;
    }
    snprintf(out, size, "%s%ld.%07ld", sign, (long)(a / 10000000), (long)(a % 10000000));
}

static const char* source_name(PrSource s) {
    switch(s) {
    case PrSrcBle:
        return "BLE advert";
    case PrSrcWifiAp:
        return "Wi-Fi access point";
    case PrSrcWifiSta:
        return "Wi-Fi client";
    case PrSrcRemoteId:
        return "Drone Remote ID";
    default:
        return "?";
    }
}

static void detail_build(PrApp* app) {
    FuriString* t = app->tmp;
    furi_string_reset(t);
    PrDevice d;
    bool found = false;
    uint32_t now = furi_get_tick();

    pr_lock(app);
    for(size_t i = 0; i < PR_MAX_DEVICES; i++) {
        const PrDevice* c = &app->tracker->devices[i];
        if(c->used && c->source == app->selected.source &&
           memcmp(c->mac, app->selected.mac, PR_MAC_LEN) == 0) {
            d = *c;
            found = true;
            break;
        }
    }
    pr_unlock(app);

    if(!found) {
        furi_string_set(t, "Device no longer tracked\n(expired).\n\nA match is a clue, not proof.");
        return;
    }

    char mac[18];
    pr_format_mac(app, d.mac, mac);
    bool safe = app->settings.safe_mode;

    furi_string_cat_printf(t, "\e#%s\n", d.label);
    furi_string_cat_printf(t, "Category: %s\n", pr_category_name(d.category));
    furi_string_cat_printf(t, "Confidence: %s\n", pr_confidence_token(d.confidence));
    furi_string_cat_printf(t, "Why: %s\n", d.reason);
    furi_string_cat_printf(t, "Source: %s\n", source_name(d.source));
    /* Marauder prints a BLE name (or a drone UAS ID) instead of the address; the
     * tracker then keys the device on a pseudo-MAC derived from that text. Say so
     * instead of presenting it as a real hardware address. */
    bool derived = false;
    uint8_t pseudo[PR_MAC_LEN];
    if(d.name[0]) {
        pr_marauder_pseudo_mac(d.name, pseudo);
        derived = memcmp(pseudo, d.mac, PR_MAC_LEN) == 0;
    }
    if(!derived && d.has_rid && d.rid.uas_id[0]) {
        pr_marauder_pseudo_mac(d.rid.uas_id, pseudo);
        derived = memcmp(pseudo, d.mac, PR_MAC_LEN) == 0;
    }
    if(derived) {
        furi_string_cat_printf(t, "MAC: not reported\n(ID derived from name)\n");
    } else {
        furi_string_cat_printf(t, "MAC: %s\n", mac);
    }
    if(d.name[0]) furi_string_cat_printf(t, "Name/SSID: %s\n", d.name);
    if(d.rssi_known) {
        furi_string_cat_printf(t, "RSSI: %d (max %d) dBm\n", (int)d.rssi_last, (int)d.rssi_max);
    } else {
        furi_string_cat_printf(t, "RSSI: -- (not reported)\n");
    }
    if(d.source == PrSrcWifiAp || d.source == PrSrcWifiSta) {
        furi_string_cat_printf(t, "Channel: %u\n", (unsigned)d.channel);
    }
    furi_string_cat_printf(t, "Hits: %u\n", (unsigned)d.hits);
    furi_string_cat_printf(
        t, "First seen: %lus ago\nLast seen: %lus ago\n", (unsigned long)((now - d.first_seen_ms) / 1000),
        (unsigned long)((now - d.last_seen_ms) / 1000));

    if(d.has_rid) {
        furi_string_cat_printf(t, "\n\e#Remote ID\n");
        furi_string_cat_printf(t, "UAS ID: %s\n", d.rid.uas_id[0] ? d.rid.uas_id : "-");
        if(safe) {
            furi_string_cat_printf(t, "Locations hidden (Safe mode)\n");
        } else {
            char lat[16], lon[16];
            if(d.rid.has_location) {
                format_e7(d.rid.lat_e7, lat, sizeof(lat));
                format_e7(d.rid.lon_e7, lon, sizeof(lon));
                furi_string_cat_printf(
                    t, "Drone: %s,\n  %s  alt %dm\n", lat, lon, (int)d.rid.alt_m);
            } else {
                furi_string_cat_printf(t, "Drone: no location\n");
            }
            if(d.rid.has_operator) {
                format_e7(d.rid.op_lat_e7, lat, sizeof(lat));
                format_e7(d.rid.op_lon_e7, lon, sizeof(lon));
                furi_string_cat_printf(t, "Operator: %s,\n  %s\n", lat, lon);
            } else {
                furi_string_cat_printf(t, "Operator: unknown\n");
            }
        }
    }
    furi_string_cat_printf(t, "\nA match is a clue, not proof.");
}

void privacy_radar_scene_detail_on_enter(void* context) {
    PrApp* app = context;
    detail_build(app);
    widget_reset(app->widget);
    widget_add_text_scroll_element(app->widget, 0, 0, 128, 64, furi_string_get_cstr(app->tmp));
    view_dispatcher_switch_to_view(app->view_dispatcher, PrViewWidget);
}

bool privacy_radar_scene_detail_on_event(void* context, SceneManagerEvent event) {
    UNUSED(context);
    UNUSED(event);
    return false;
}

void privacy_radar_scene_detail_on_exit(void* context) {
    PrApp* app = context;
    widget_reset(app->widget);
}
