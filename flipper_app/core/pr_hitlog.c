/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 T. Corven
 */
/*
 * Burned — rolling hit log, pure formatting part (see pr_hitlog.h, DESIGN.md §11).
 * Plain C99, no furi, no malloc, no floats.
 */
#include "pr_hitlog.h"

#include <string.h>

#include "pr_protocol.h"
#include "pr_signatures.h"

const char pr_hitlog_header[] =
    "time,event,category,confidence,label,reason,source,mac,name,rssi,channel,lat,lon,backend";

/* ---- low-level appenders: return the new position, or `size` once anything overflowed ---- */

static size_t put_ch(char* buf, size_t size, size_t pos, char c) {
    if(pos >= size) return size;
    buf[pos] = c;
    return pos + 1;
}

static size_t put_str(char* buf, size_t size, size_t pos, const char* s) {
    while(*s) {
        pos = put_ch(buf, size, pos, *s++);
        if(pos >= size) return size;
    }
    return pos;
}

/* Unsigned decimal, zero padded to at least `min_digits` digits. */
static size_t put_uint(char* buf, size_t size, size_t pos, uint32_t v, unsigned min_digits) {
    char tmp[11];
    unsigned n = 0;
    do {
        tmp[n++] = (char)('0' + (v % 10u));
        v /= 10u;
    } while(v);
    while(n < min_digits && n < sizeof(tmp)) tmp[n++] = '0';
    while(n) {
        pos = put_ch(buf, size, pos, tmp[--n]);
        if(pos >= size) return size;
    }
    return pos;
}

static size_t put_int(char* buf, size_t size, size_t pos, int32_t v) {
    uint32_t mag = (uint32_t)v;
    if(v < 0) {
        pos = put_ch(buf, size, pos, '-');
        mag = 0u - mag; /* well defined for INT32_MIN */
    }
    return put_uint(buf, size, pos, mag, 1);
}

/* degrees*1e7 -> "-74.0060000" by integer math. */
static size_t put_e7(char* buf, size_t size, size_t pos, int32_t v) {
    uint32_t mag = (uint32_t)v;
    if(v < 0) {
        pos = put_ch(buf, size, pos, '-');
        mag = 0u - mag;
    }
    pos = put_uint(buf, size, pos, mag / 10000000u, 1);
    pos = put_ch(buf, size, pos, '.');
    return put_uint(buf, size, pos, mag % 10000000u, 7);
}

size_t pr_csv_put_text(char* buf, size_t size, size_t pos, const char* s) {
    if(pos >= size) return size;
    bool quote = false;
    for(const char* p = s; *p; p++) {
        if(*p == ',' || *p == '"' || *p == '\r' || *p == '\n') {
            quote = true;
            break;
        }
    }
    char first = s[0];
    bool prefix = first == '=' || first == '+' || first == '-' || first == '@' ||
                  first == '\t' || first == '\r';
    if(quote) pos = put_ch(buf, size, pos, '"');
    if(prefix) pos = put_ch(buf, size, pos, '\'');
    for(const char* p = s; *p; p++) {
        if(*p == '"') pos = put_ch(buf, size, pos, '"');
        pos = put_ch(buf, size, pos, *p);
        if(pos >= size) return size;
    }
    if(quote) pos = put_ch(buf, size, pos, '"');
    return pos;
}

static const char* source_text(PrSource s) {
    switch(s) {
    case PrSrcBle:
        return "BLE";
    case PrSrcWifiAp:
        return "WiFi AP";
    case PrSrcWifiSta:
        return "WiFi client";
    case PrSrcRemoteId:
        return "Remote ID";
    default:
        return "?";
    }
}

size_t pr_hitlog_format_row(
    char* buf,
    size_t size,
    const PrHitMeta* meta,
    const PrDevice* dev) {
    if(size == 0) return 0;
    size_t pos = 0;

    pos = pr_csv_put_text(buf, size, pos, meta->time);
    pos = put_ch(buf, size, pos, ',');
    pos = pr_csv_put_text(buf, size, pos, meta->event);
    pos = put_ch(buf, size, pos, ',');
    pos = pr_csv_put_text(buf, size, pos, pr_category_name(dev->category));
    pos = put_ch(buf, size, pos, ',');
    pos = pr_csv_put_text(buf, size, pos, pr_confidence_token(dev->confidence));
    pos = put_ch(buf, size, pos, ',');
    pos = pr_csv_put_text(buf, size, pos, dev->label);
    pos = put_ch(buf, size, pos, ',');
    pos = pr_csv_put_text(buf, size, pos, dev->reason);
    pos = put_ch(buf, size, pos, ',');
    pos = put_str(buf, size, pos, source_text(dev->source));
    pos = put_ch(buf, size, pos, ',');

    char mac[18];
    pr_protocol_format_mac(dev->mac, mac);
    if(meta->safe_mode) memcpy(&mac[9], "xx:xx:xx", 8);
    pos = put_str(buf, size, pos, mac);
    pos = put_ch(buf, size, pos, ',');

    pos = pr_csv_put_text(buf, size, pos, dev->name);
    pos = put_ch(buf, size, pos, ',');
    if(dev->rssi_known) pos = put_int(buf, size, pos, dev->rssi_last);
    pos = put_ch(buf, size, pos, ',');
    if(dev->channel) pos = put_uint(buf, size, pos, dev->channel, 1);
    pos = put_ch(buf, size, pos, ',');
    bool loc = dev->has_rid && dev->rid.has_location && !meta->safe_mode;
    if(loc) pos = put_e7(buf, size, pos, dev->rid.lat_e7);
    pos = put_ch(buf, size, pos, ',');
    if(loc) pos = put_e7(buf, size, pos, dev->rid.lon_e7);
    pos = put_ch(buf, size, pos, ',');
    pos = pr_csv_put_text(buf, size, pos, meta->backend);
    pos = put_ch(buf, size, pos, '\n');

    if(pos >= size) { /* need room for the NUL too */
        buf[0] = '\0';
        return 0;
    }
    buf[pos] = '\0';
    return pos;
}

uint32_t pr_hitlog_rows_to_drop(uint32_t existing_rows, uint32_t pending_rows) {
    if(pending_rows >= PR_HITLOG_MAX) return existing_rows;
    if(existing_rows + pending_rows <= PR_HITLOG_MAX) return 0;
    return existing_rows + pending_rows - PR_HITLOG_MAX;
}
