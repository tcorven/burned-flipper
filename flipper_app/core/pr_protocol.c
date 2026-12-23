/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 T. Corven
 */
/* Burned - line protocol implementation (see pr_protocol.h, DESIGN.md section 3). */
#include "pr_protocol.h"

#include <stdio.h>
#include <string.h>

#define PR_MAX_FIELDS 16

uint8_t pr_protocol_checksum(const char* data, size_t len) {
    uint8_t x = 0;
    if(!data) return 0;
    for(size_t i = 0; i < len; i++) x ^= (uint8_t)data[i];
    return x;
}

static int hex_val(char c) {
    if(c >= '0' && c <= '9') return c - '0';
    if(c >= 'a' && c <= 'f') return c - 'a' + 10;
    if(c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

void pr_protocol_format_mac(const uint8_t mac[PR_MAC_LEN], char out[18]) {
    static const char hexd[] = "0123456789ABCDEF";
    size_t p = 0;
    for(size_t i = 0; i < PR_MAC_LEN; i++) {
        out[p++] = hexd[(mac[i] >> 4) & 0xF];
        out[p++] = hexd[mac[i] & 0xF];
        if(i + 1 < PR_MAC_LEN) out[p++] = ':';
    }
    out[p] = '\0';
}

bool pr_protocol_parse_mac(const char* s, uint8_t mac[PR_MAC_LEN]) {
    uint8_t tmp[PR_MAC_LEN];
    if(!s || !mac) return false;
    if(strlen(s) != 17) return false;
    for(size_t i = 0; i < PR_MAC_LEN; i++) {
        const char* p = s + i * 3;
        int h = hex_val(p[0]);
        int l = hex_val(p[1]);
        if(h < 0 || l < 0) return false;
        if(i + 1 < PR_MAC_LEN && p[2] != ':' && p[2] != '-') return false;
        tmp[i] = (uint8_t)((h << 4) | l);
    }
    memcpy(mac, tmp, PR_MAC_LEN);
    return true;
}

/* ---- small field parsers ---- */

static bool is_empty_field(const char* f) {
    return f[0] == '\0' || (f[0] == '-' && f[1] == '\0');
}

/* Signed decimal with range check. */
static bool parse_int(const char* s, int64_t min, int64_t max, int64_t* out) {
    bool neg = false;
    int64_t v = 0;
    size_t digits = 0;
    if(*s == '-') {
        neg = true;
        s++;
    } else if(*s == '+') {
        s++;
    }
    if(*s == '\0') return false;
    for(; *s; s++) {
        if(*s < '0' || *s > '9') return false;
        if(++digits > 15) return false;
        v = v * 10 + (*s - '0');
    }
    if(neg) v = -v;
    if(v < min || v > max) return false;
    *out = v;
    return true;
}

/* 1..max_digits hex digits (no prefix). */
static bool parse_hex(const char* s, size_t max_digits, uint32_t* out) {
    uint32_t v = 0;
    size_t n = 0;
    for(; *s; s++) {
        int h = hex_val(*s);
        if(h < 0) return false;
        if(++n > max_digits) return false;
        v = (v << 4) | (uint32_t)h;
    }
    if(n == 0) return false;
    *out = v;
    return true;
}

static void copy_str(char* dst, size_t dst_size, const char* src) {
    size_t n = strlen(src);
    if(n >= dst_size) n = dst_size - 1;
    memcpy(dst, src, n);
    dst[n] = '\0';
}

/* Copy a string field; "-" means empty. */
static void copy_field(char* dst, size_t dst_size, const char* f) {
    if(is_empty_field(f)) dst[0] = '\0';
    else copy_str(dst, dst_size, f);
}

static bool parse_rssi(const char* f, int8_t* out) {
    int64_t v;
    if(!parse_int(f, -128, 127, &v)) return false;
    *out = (int8_t)v;
    return true;
}

static bool parse_channel(const char* f, uint8_t* out) {
    int64_t v;
    if(!parse_int(f, 0, 200, &v)) return false;
    *out = (uint8_t)v;
    return true;
}

static bool parse_u32(const char* f, uint32_t* out) {
    int64_t v;
    if(f[0] == '-' || f[0] == '+') return false;
    if(!parse_int(f, 0, 4294967295LL, &v)) return false;
    *out = (uint32_t)v;
    return true;
}

/* Optional coordinate: "-" => *present=false. */
static bool parse_opt_int(const char* f, int64_t min, int64_t max, bool* present, int64_t* out) {
    if(is_empty_field(f)) {
        *present = false;
        *out = 0;
        return true;
    }
    *present = true;
    return parse_int(f, min, max, out);
}

/* ---- per-type parsers; f[0]="PR", f[1]=type, payload starts at f[2] ---- */

static bool parse_ble(char** f, PrMessage* m) {
    if(!pr_protocol_parse_mac(f[2], m->mac)) return false;
    if(!parse_rssi(f[3], &m->rssi)) return false;
    if(f[4][0] == 'P' && f[4][1] == '\0') m->addr_random = false;
    else if(f[4][0] == 'R' && f[4][1] == '\0') m->addr_random = true;
    else return false;

    if(!is_empty_field(f[5])) {
        uint32_t cid;
        if(!parse_hex(f[5], 4, &cid)) return false;
        m->has_cid = true;
        m->cid = (uint16_t)cid;
    }

    if(!is_empty_field(f[6])) {
        char* p = f[6];
        for(;;) {
            char* semi = strchr(p, ';');
            uint32_t u;
            if(semi) *semi = '\0';
            if(!parse_hex(p, 4, &u)) return false;
            if(m->uuid_count < PR_MAX_UUIDS) m->uuids[m->uuid_count++] = (uint16_t)u;
            if(!semi) break;
            p = semi + 1;
        }
    }

    copy_field(m->name, sizeof(m->name), f[7]);
    return true;
}

static bool parse_wap(char** f, PrMessage* m) {
    if(!pr_protocol_parse_mac(f[2], m->mac)) return false;
    if(!parse_rssi(f[3], &m->rssi)) return false;
    if(!parse_channel(f[4], &m->channel)) return false;
    copy_field(m->name, sizeof(m->name), f[5]);

    if(!is_empty_field(f[6])) {
        char* p = f[6];
        for(;;) {
            char* semi = strchr(p, ';');
            uint32_t u;
            if(semi) *semi = '\0';
            if(strlen(p) != 6 || !parse_hex(p, 6, &u)) return false;
            if(m->ieoui_count < PR_MAX_IEOUIS) m->ieouis[m->ieoui_count++] = u;
            if(!semi) break;
            p = semi + 1;
        }
    }
    return true;
}

static bool parse_sta(char** f, PrMessage* m) {
    if(!pr_protocol_parse_mac(f[2], m->mac)) return false;
    if(!parse_rssi(f[3], &m->rssi)) return false;
    if(!parse_channel(f[4], &m->channel)) return false;
    return pr_protocol_parse_mac(f[5], m->bssid);
}

static bool parse_rid(char** f, PrMessage* m) {
    bool p_lat, p_lon, p_alt, p_olat, p_olon;
    int64_t lat, lon, alt, olat, olon;

    if(!pr_protocol_parse_mac(f[2], m->mac)) return false;
    if(!parse_rssi(f[3], &m->rssi)) return false;
    if(f[4][1] != '\0' || (f[4][0] != 'B' && f[4][0] != 'W' && f[4][0] != 'N')) return false;
    m->transport = f[4][0];
    copy_field(m->rid.uas_id, sizeof(m->rid.uas_id), f[5]);

    if(!parse_opt_int(f[6], -900000000LL, 900000000LL, &p_lat, &lat)) return false;
    if(!parse_opt_int(f[7], -1800000000LL, 1800000000LL, &p_lon, &lon)) return false;
    if(!parse_opt_int(f[8], -32768, 32767, &p_alt, &alt)) return false;
    if(!parse_opt_int(f[9], -900000000LL, 900000000LL, &p_olat, &olat)) return false;
    if(!parse_opt_int(f[10], -1800000000LL, 1800000000LL, &p_olon, &olon)) return false;

    if(p_lat && p_lon) {
        m->rid.has_location = true;
        m->rid.lat_e7 = (int32_t)lat;
        m->rid.lon_e7 = (int32_t)lon;
        m->rid.alt_m = (int16_t)(p_alt ? alt : 0);
    }
    if(p_olat && p_olon) {
        m->rid.has_operator = true;
        m->rid.op_lat_e7 = (int32_t)olat;
        m->rid.op_lon_e7 = (int32_t)olon;
    }
    return true;
}

static bool parse_hello(char** f, PrMessage* m) {
    copy_field(m->fw_version, sizeof(m->fw_version), f[2]);
    copy_field(m->chip, sizeof(m->chip), f[3]);
    copy_field(m->caps, sizeof(m->caps), f[4]);
    return true;
}

static bool parse_stat(char** f, PrMessage* m) {
    return parse_u32(f[2], &m->uptime_s) && parse_u32(f[3], &m->ble_seen) &&
           parse_u32(f[4], &m->wifi_seen) && parse_u32(f[5], &m->dropped);
}

bool pr_protocol_parse_line(const char* line, PrMessage* out) {
    char work[PR_LINE_MAX + 1];
    char* fields[PR_MAX_FIELDS + 1];
    size_t nf = 0;
    size_t len;
    char* star;
    PrMsgType type;
    size_t need;
    bool ok;

    if(!out) return false;
    memset(out, 0, sizeof(*out));
    if(!line) return false;

    len = strlen(line);
    while(len > 0 && (line[len - 1] == '\r' || line[len - 1] == '\n')) len--;
    if(len > PR_LINE_MAX || len < 5) return false;
    if(line[0] != '$') return false;
    memcpy(work, line, len);
    work[len] = '\0';

    /* optional checksum: last '*' followed by exactly two hex digits */
    star = strrchr(work, '*');
    if(star) {
        int h, l;
        if(strlen(star) != 3) return false;
        h = hex_val(star[1]);
        l = hex_val(star[2]);
        if(h < 0 || l < 0) return false;
        if(pr_protocol_checksum(work + 1, (size_t)(star - work - 1)) != (uint8_t)((h << 4) | l))
            return false;
        *star = '\0';
    }

    /* split body (after '$') on commas */
    {
        char* p = work + 1;
        for(;;) {
            char* comma = strchr(p, ',');
            if(nf >= PR_MAX_FIELDS) return false;
            fields[nf++] = p;
            if(!comma) break;
            *comma = '\0';
            p = comma + 1;
        }
    }
    if(nf < 2 || strcmp(fields[0], "PR") != 0) return false;

    if(strcmp(fields[1], "HELLO") == 0) {
        type = PrMsgHello;
        need = 5;
    } else if(strcmp(fields[1], "BLE") == 0) {
        type = PrMsgBle;
        need = 8;
    } else if(strcmp(fields[1], "WAP") == 0) {
        type = PrMsgWap;
        need = 7;
    } else if(strcmp(fields[1], "STA") == 0) {
        type = PrMsgSta;
        need = 6;
    } else if(strcmp(fields[1], "RID") == 0) {
        type = PrMsgRid;
        need = 11;
    } else if(strcmp(fields[1], "STAT") == 0) {
        type = PrMsgStat;
        need = 6;
    } else {
        return false;
    }
    if(nf != need) return false;

    switch(type) {
    case PrMsgHello:
        ok = parse_hello(fields, out);
        break;
    case PrMsgBle:
        ok = parse_ble(fields, out);
        break;
    case PrMsgWap:
        ok = parse_wap(fields, out);
        break;
    case PrMsgSta:
        ok = parse_sta(fields, out);
        break;
    case PrMsgRid:
        ok = parse_rid(fields, out);
        break;
    default:
        ok = parse_stat(fields, out);
        break;
    }
    if(!ok) {
        memset(out, 0, sizeof(*out));
        return false;
    }
    out->type = type;
    return true;
}

size_t pr_protocol_seal_line(char* buf, size_t size) {
    size_t len;
    uint8_t cs;
    static const char hexd[] = "0123456789ABCDEF";
    if(!buf || size == 0) return 0;
    {
        const char* nul = memchr(buf, '\0', size);
        if(!nul) return 0;
        len = (size_t)(nul - buf);
    }
    if(len == 0 || buf[0] != '$') return 0;
    if(len + 5 > size) return 0; /* '*' H H '\n' NUL */
    cs = pr_protocol_checksum(buf + 1, len - 1);
    buf[len++] = '*';
    buf[len++] = hexd[cs >> 4];
    buf[len++] = hexd[cs & 0xF];
    buf[len++] = '\n';
    buf[len] = '\0';
    return len;
}

size_t pr_protocol_build_command(char* buf, size_t size, const char* cmd, const char* arg) {
    int n;
    if(!buf || size == 0 || !cmd) return 0;
    if(arg) n = snprintf(buf, size, "$PR,CMD,%s,%s", cmd, arg);
    else n = snprintf(buf, size, "$PR,CMD,%s", cmd);
    if(n < 0 || (size_t)n >= size) {
        buf[0] = '\0';
        return 0;
    }
    return pr_protocol_seal_line(buf, size);
}

void pr_line_assembler_reset(PrLineAssembler* a) {
    if(!a) return;
    a->len = 0;
    a->overflow = false;
    a->buf[0] = '\0';
}

bool pr_line_assembler_feed(PrLineAssembler* a, char c, const char** out_line) {
    if(!a) return false;
    if(c == '\r') return false;
    if(c == '\n') {
        bool have = !a->overflow && a->len > 0;
        if(have) {
            a->buf[a->len] = '\0';
            if(out_line) *out_line = a->buf;
        }
        a->len = 0;
        a->overflow = false;
        return have;
    }
    if(a->overflow) return false;
    if(a->len >= PR_LINE_MAX) {
        a->overflow = true;
        a->len = 0;
        return false;
    }
    a->buf[a->len++] = c;
    return false;
}
