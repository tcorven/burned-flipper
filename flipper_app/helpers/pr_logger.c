/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 T. Corven
 */
#include "pr_logger.h"
#include "pr_storage.h"
#include "../core/pr_protocol.h"

#include <furi.h>
#include <furi_hal_rtc.h>

#define TAG "PrLogger"

#define PR_LOG_RATE_SLOTS 16

typedef struct {
    uint8_t mac[PR_MAC_LEN];
    uint32_t tick;
    bool used;
} PrRateSlot;

struct PrLogger {
    Storage* storage;
    File* file;
    bool is_open;
    PrRateSlot rate[PR_LOG_RATE_SLOTS];
    size_t rate_next;
};

PrLogger* pr_logger_alloc(Storage* storage) {
    PrLogger* l = malloc(sizeof(PrLogger));
    memset(l, 0, sizeof(PrLogger));
    l->storage = storage;
    l->file = storage_file_alloc(storage);
    return l;
}

void pr_logger_free(PrLogger* l) {
    furi_check(l);
    pr_logger_close(l);
    storage_file_free(l->file);
    free(l);
}

bool pr_logger_open(PrLogger* l) {
    furi_check(l);
    if(l->is_open) return true;
    pr_storage_ensure_dirs(l->storage);
    char path[48];
    snprintf(path, sizeof(path), PR_LOG_DIR "/pr_%lu.csv", (unsigned long)furi_hal_rtc_get_timestamp());
    if(!storage_file_open(l->file, path, FSAM_WRITE, FSOM_CREATE_ALWAYS)) {
        FURI_LOG_E(TAG, "Cannot open %s", path);
        storage_file_close(l->file);
        return false;
    }
    static const char header[] =
        "time_s,event,category,confidence,label,reason,source,mac,name,rssi,channel,lat_e7,lon_e7\n";
    storage_file_write(l->file, header, sizeof(header) - 1);
    l->is_open = true;
    memset(l->rate, 0, sizeof(l->rate));
    FURI_LOG_I(TAG, "Logging to %s", path);
    return true;
}

void pr_logger_close(PrLogger* l) {
    furi_check(l);
    if(!l->is_open) return;
    storage_file_close(l->file);
    l->is_open = false;
}

bool pr_logger_is_open(const PrLogger* l) {
    return l->is_open;
}

/* Append s as a CSV field (quoted if needed). Returns new position. */
static size_t csv_field(char* out, size_t pos, size_t size, const char* s) {
    bool quote = false;
    for(const char* p = s; *p; p++) {
        if(*p == ',' || *p == '"' || *p == '\n' || *p == '\r') quote = true;
    }
    if(quote && pos + 1 < size) out[pos++] = '"';
    for(const char* p = s; *p && pos + 3 < size; p++) {
        if(*p == '"') out[pos++] = '"';
        out[pos++] = (*p == '\n' || *p == '\r') ? ' ' : *p;
    }
    if(quote && pos + 1 < size) out[pos++] = '"';
    return pos;
}

static const char* source_token(PrSource s) {
    switch(s) {
    case PrSrcBle:
        return "BLE";
    case PrSrcWifiAp:
        return "WIFI_AP";
    case PrSrcWifiSta:
        return "WIFI_STA";
    case PrSrcRemoteId:
        return "RID";
    default:
        return "?";
    }
}

static bool rate_limited(PrLogger* l, const PrDevice* dev) {
    uint32_t now = furi_get_tick();
    for(size_t i = 0; i < PR_LOG_RATE_SLOTS; i++) {
        PrRateSlot* r = &l->rate[i];
        if(r->used && memcmp(r->mac, dev->mac, PR_MAC_LEN) == 0) {
            if(now - r->tick < 1000) return true;
            r->tick = now;
            return false;
        }
    }
    PrRateSlot* r = &l->rate[l->rate_next];
    l->rate_next = (l->rate_next + 1) % PR_LOG_RATE_SLOTS;
    r->used = true;
    memcpy(r->mac, dev->mac, PR_MAC_LEN);
    r->tick = now;
    return false;
}

void pr_logger_log(PrLogger* l, const char* event, const PrDevice* dev, bool safe_mode) {
    furi_check(l);
    if(!l->is_open) return;
    if(strcmp(event, "RID") == 0 && rate_limited(l, dev)) return;

    char mac[18];
    pr_protocol_format_mac(dev->mac, mac);
    if(safe_mode) {
        mac[9] = 'x';
        mac[10] = 'x';
        mac[12] = 'x';
        mac[13] = 'x';
        mac[15] = 'x';
        mac[16] = 'x';
    }

    char row[400];
    size_t n = 0;
    n += snprintf(row + n, sizeof(row) - n, "%lu,%s,%s,%s,", (unsigned long)(furi_get_tick() / 1000), event,
        pr_category_token(dev->category), pr_confidence_token(dev->confidence));
    n = csv_field(row, n, sizeof(row), dev->label);
    row[n++] = ',';
    n = csv_field(row, n, sizeof(row), dev->reason);
    n += snprintf(row + n, sizeof(row) - n, ",%s,%s,", source_token(dev->source), mac);
    n = csv_field(row, n, sizeof(row), dev->name);
    if(dev->rssi_known) {
        n += snprintf(row + n, sizeof(row) - n, ",%d,%u,", (int)dev->rssi_last, (unsigned)dev->channel);
    } else {
        n += snprintf(row + n, sizeof(row) - n, ",,%u,", (unsigned)dev->channel); /* rssi unknown: empty */
    }
    if(dev->has_rid && dev->rid.has_location && !safe_mode) {
        n += snprintf(row + n, sizeof(row) - n, "%ld,%ld", (long)dev->rid.lat_e7, (long)dev->rid.lon_e7);
    } else {
        n += snprintf(row + n, sizeof(row) - n, ",");
    }
    if(n < sizeof(row) - 1) row[n++] = '\n';
    storage_file_write(l->file, row, n);
    storage_file_sync(l->file);
}
