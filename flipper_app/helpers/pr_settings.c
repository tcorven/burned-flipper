/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 T. Corven
 */
#include "pr_settings.h"

#include <flipper_format/flipper_format.h>
#include <furi.h>

#define TAG                  "PrSettings"
#define PR_SETTINGS_FILETYPE "Burned Settings"
#define PR_SETTINGS_VERSION  1

const int8_t pr_rssi_options[5] = {-100, -90, -80, -70, -60};
const uint16_t pr_expire_options[4] = {30, 60, 120, 300};

void pr_settings_defaults(PrSettings* s) {
    furi_check(s);
    memset(s, 0, sizeof(PrSettings));
    s->uart = PrUartAuto;
    s->otg_5v = true;
    s->scan_mode = PrScanAll;
    s->min_rssi = -100;
    s->min_conf = PrConfLow;
    s->alert = PrAlertVibro;
    s->alert_at = PrConfHigh;
    s->expire_s = 120;
    s->safe_mode = false;
    s->csv_log = false;
    s->hit_log = true;
    s->backend = PrBackendMarauder;
    s->cat_mask = PR_ALL_CATEGORIES_MASK;
}

static void pr_settings_sanitize(PrSettings* s) {
    if(s->uart >= PrUartCount) s->uart = PrUartAuto;
    if(s->backend >= PrBackendCount) s->backend = PrBackendMarauder;
    if(s->scan_mode >= PrScanCount) s->scan_mode = PrScanAll;
    if(s->alert >= PrAlertCount) s->alert = PrAlertVibro;
    if(s->min_conf < PrConfLow || s->min_conf > PrConfHigh) s->min_conf = PrConfLow;
    if(s->alert_at < PrConfMed || s->alert_at > PrConfHigh) s->alert_at = PrConfHigh;
    if(s->min_rssi < -100) s->min_rssi = -100;
    if(s->min_rssi > -60) s->min_rssi = -60;
    bool ok = false;
    for(size_t i = 0; i < COUNT_OF(pr_expire_options); i++) {
        if(s->expire_s == pr_expire_options[i]) ok = true;
    }
    if(!ok) s->expire_s = 120;
    s->cat_mask &= PR_ALL_CATEGORIES_MASK;
}

bool pr_settings_load(Storage* storage, PrSettings* s) {
    furi_check(storage);
    pr_settings_defaults(s);

    FlipperFormat* ff = flipper_format_file_alloc(storage);
    FuriString* str = furi_string_alloc();
    bool loaded = false;
    do {
        if(!flipper_format_file_open_existing(ff, PR_SETTINGS_PATH)) break;
        uint32_t version = 0;
        if(!flipper_format_read_header(ff, str, &version)) break;
        if(furi_string_cmp_str(str, PR_SETTINGS_FILETYPE) != 0 ||
           version != PR_SETTINGS_VERSION)
            break;

        uint32_t v = 0;
        int32_t sv = 0;
        bool b = false;
        if(flipper_format_read_uint32(ff, "Uart", &v, 1)) s->uart = (uint8_t)v;
        if(flipper_format_read_bool(ff, "Power5V", &b, 1)) s->otg_5v = b;
        if(flipper_format_read_uint32(ff, "ScanMode", &v, 1)) s->scan_mode = (uint8_t)v;
        if(flipper_format_read_int32(ff, "MinRssi", &sv, 1)) s->min_rssi = (int8_t)sv;
        if(flipper_format_read_uint32(ff, "MinConf", &v, 1)) s->min_conf = (uint8_t)v;
        if(flipper_format_read_uint32(ff, "Alert", &v, 1)) s->alert = (uint8_t)v;
        if(flipper_format_read_uint32(ff, "AlertAt", &v, 1)) s->alert_at = (uint8_t)v;
        if(flipper_format_read_uint32(ff, "ExpireS", &v, 1)) s->expire_s = (uint16_t)v;
        if(flipper_format_read_bool(ff, "SafeMode", &b, 1)) s->safe_mode = b;
        if(flipper_format_read_bool(ff, "CsvLog", &b, 1)) s->csv_log = b;
        if(flipper_format_read_bool(ff, "HitLog", &b, 1)) s->hit_log = b;
        /* "Backend" replaced the old boolean "Demo": migrate old files. */
        if(flipper_format_read_uint32(ff, "Backend", &v, 1)) {
            s->backend = (uint8_t)v;
        } else if(flipper_format_read_bool(ff, "Demo", &b, 1) && b) {
            s->backend = PrBackendDemo;
        }
        if(flipper_format_read_uint32(ff, "CategoryMask", &v, 1)) s->cat_mask = (uint8_t)v;
        loaded = true;
    } while(false);

    furi_string_free(str);
    flipper_format_free(ff);
    pr_settings_sanitize(s);
    if(!loaded) FURI_LOG_I(TAG, "No valid settings file, using defaults");
    return loaded;
}

bool pr_settings_save(Storage* storage, const PrSettings* s) {
    furi_check(storage);
    FlipperFormat* ff = flipper_format_file_alloc(storage);
    bool ok = false;
    do {
        if(!flipper_format_file_open_always(ff, PR_SETTINGS_PATH)) break;
        if(!flipper_format_write_header_cstr(ff, PR_SETTINGS_FILETYPE, PR_SETTINGS_VERSION))
            break;
        uint32_t v;
        int32_t sv;
        bool b;
        v = s->uart;
        if(!flipper_format_write_uint32(ff, "Uart", &v, 1)) break;
        b = s->otg_5v;
        if(!flipper_format_write_bool(ff, "Power5V", &b, 1)) break;
        v = s->scan_mode;
        if(!flipper_format_write_uint32(ff, "ScanMode", &v, 1)) break;
        sv = s->min_rssi;
        if(!flipper_format_write_int32(ff, "MinRssi", &sv, 1)) break;
        v = s->min_conf;
        if(!flipper_format_write_uint32(ff, "MinConf", &v, 1)) break;
        v = s->alert;
        if(!flipper_format_write_uint32(ff, "Alert", &v, 1)) break;
        v = s->alert_at;
        if(!flipper_format_write_uint32(ff, "AlertAt", &v, 1)) break;
        v = s->expire_s;
        if(!flipper_format_write_uint32(ff, "ExpireS", &v, 1)) break;
        b = s->safe_mode;
        if(!flipper_format_write_bool(ff, "SafeMode", &b, 1)) break;
        b = s->csv_log;
        if(!flipper_format_write_bool(ff, "CsvLog", &b, 1)) break;
        b = s->hit_log;
        if(!flipper_format_write_bool(ff, "HitLog", &b, 1)) break;
        v = s->backend;
        if(!flipper_format_write_uint32(ff, "Backend", &v, 1)) break;
        v = s->cat_mask;
        if(!flipper_format_write_uint32(ff, "CategoryMask", &v, 1)) break;
        ok = true;
    } while(false);
    flipper_format_free(ff);
    if(!ok) FURI_LOG_E(TAG, "Failed to save settings");
    return ok;
}

void pr_settings_to_filter(const PrSettings* s, PrTrackerFilter* f) {
    f->min_rssi = s->min_rssi;
    f->min_confidence = (PrConfidence)s->min_conf;
    f->expiry_ms = (uint32_t)s->expire_s * 1000u;
    f->category_mask = s->cat_mask;
}
