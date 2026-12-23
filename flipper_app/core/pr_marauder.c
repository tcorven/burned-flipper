/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 T. Corven
 */
/* Burned - ESP32 Marauder backend (see pr_marauder.h, DESIGN.md section 9).
 *
 * Pure C99, no heap, no floating point, small stack. The parser works on the
 * input line in place (pointer + length, no copies of the whole line).
 *
 * Flock design decision (documented deviation from the "hold until Serial"
 * wording in the header comment): Marauder prints a Flock hit as 3 lines.
 * The parser API is one-line-in / one-message-out, so holding the first line
 * and emitting later could lose a message when another line interrupts. Instead:
 *   "<rssi> <MAC>"   -> emitted immediately (tag marauder-flock, no name);
 *   " Name: <n>"     -> a second PrMsgBle for the same MAC with name set
 *                       (the tracker merges by MAC and keeps the name);
 *   " Serial: <s>"   -> if no name was seen, a PrMsgBle with name = serial
 *                       (ignored when "N/A"/empty or a name was already given).
 * Any other line cancels the pending Flock context. flock_msg holds the first
 * message so Name/Serial lines can reuse MAC and RSSI.
 */
#include "pr_marauder.h"

#include <stdio.h>
#include <string.h>

#define MRD_MAX_RID_FIELDS 32

/* ------------------------------------------------------------------ */
/* small helpers                                                      */
/* ------------------------------------------------------------------ */

static bool is_ws(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

static char lower_c(char c) {
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

static int hexval(char c) {
    if(c >= '0' && c <= '9') return c - '0';
    if(c >= 'a' && c <= 'f') return c - 'a' + 10;
    if(c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static bool starts_with(const char* s, size_t n, const char* prefix) {
    size_t pl = strlen(prefix);
    return n >= pl && memcmp(s, prefix, pl) == 0;
}

/* Exactly "aa:bb:cc:dd:ee:ff" (17 chars, case-insensitive). */
static bool parse_mac_exact(const char* s, size_t n, uint8_t mac[PR_MAC_LEN]) {
    if(n != 17) return false;
    for(size_t i = 0; i < PR_MAC_LEN; i++) {
        int hi = hexval(s[i * 3]);
        int lo = hexval(s[i * 3 + 1]);
        if(hi < 0 || lo < 0) return false;
        if(i < 5 && s[i * 3 + 2] != ':') return false;
        mac[i] = (uint8_t)((hi << 4) | lo);
    }
    return true;
}

static bool eq_ci(const char* a, const char* b, size_t n) {
    for(size_t i = 0; i < n; i++) {
        if(lower_c(a[i]) != lower_c(b[i])) return false;
    }
    return true;
}

/* Copy with truncation to size-1; control chars become '_'. */
static void copy_clean(char* dst, size_t size, const char* src, size_t n) {
    size_t i;
    if(size == 0) return;
    if(n > size - 1) n = size - 1;
    for(i = 0; i < n; i++) {
        unsigned char c = (unsigned char)src[i];
        dst[i] = (c < 0x20 || c == 0x7F) ? '_' : (char)c;
    }
    dst[n] = '\0';
}

/* Optional '-', then 1..4 digits, whole [s, s+n) consumed. */
static bool parse_int(const char* s, size_t n, int* out) {
    size_t i = 0;
    bool neg = false;
    int v = 0;
    if(n == 0) return false;
    if(s[0] == '-') {
        neg = true;
        i = 1;
    }
    if(i >= n || n - i > 4) return false;
    for(; i < n; i++) {
        if(s[i] < '0' || s[i] > '9') return false;
        v = v * 10 + (s[i] - '0');
    }
    *out = neg ? -v : v;
    return true;
}

/* Valid RSSI is -127..-1 (0 and positives are not real Marauder RSSI). */
static bool rssi_ok(int v) {
    return v >= -127 && v <= -1;
}

/* Parse a leading RSSI token ("-67"); returns chars consumed (0 = none).
 * The token must be followed by whitespace. */
static size_t take_rssi(const char* s, size_t n, int* rssi) {
    size_t i = 0;
    if(n && s[0] == '-') i = 1;
    while(i < n && s[i] >= '0' && s[i] <= '9') i++;
    if(i == 0 || i >= n || !is_ws(s[i])) return 0;
    if(!parse_int(s, i, rssi) || !rssi_ok(*rssi)) return 0;
    return i;
}

/* Decimal "-74.0060000" -> value * 10^7 (extra decimals ignored). */
static bool parse_dec_e7(const char* s, size_t n, int64_t* out) {
    size_t i = 0;
    bool neg = false, any = false;
    int64_t ip = 0, fp = 0;
    int fd = 0;
    if(n && (s[0] == '-' || s[0] == '+')) {
        neg = s[0] == '-';
        i = 1;
    }
    for(; i < n && s[i] >= '0' && s[i] <= '9'; i++) {
        any = true;
        if(ip > 99999999) return false;
        ip = ip * 10 + (s[i] - '0');
    }
    if(i < n && s[i] == '.') {
        i++;
        for(; i < n && s[i] >= '0' && s[i] <= '9'; i++) {
            any = true;
            if(fd < 7) {
                fp = fp * 10 + (s[i] - '0');
                fd++;
            }
        }
    }
    if(!any || i != n) return false;
    while(fd < 7) {
        fp *= 10;
        fd++;
    }
    *out = (ip * 10000000 + fp) * (neg ? -1 : 1);
    return true;
}

/* ------------------------------------------------------------------ */
/* public small API                                                   */
/* ------------------------------------------------------------------ */

static void pseudo_mac_n(const char* s, size_t n, uint8_t mac[PR_MAC_LEN]) {
    uint64_t h = 14695981039346656037ULL;
    for(size_t i = 0; i < n; i++) {
        h ^= (uint8_t)s[i];
        h *= 1099511628211ULL;
    }
    for(size_t i = 0; i < PR_MAC_LEN; i++) mac[i] = (uint8_t)(h >> (8 * i));
    mac[0] = (uint8_t)((mac[0] & 0xFC) | 0x02);
}

void pr_marauder_pseudo_mac(const char* s, uint8_t mac[PR_MAC_LEN]) {
    if(!mac) return;
    pseudo_mac_n(s ? s : "", s ? strlen(s) : 0, mac);
}

static bool take_num(const char** p, uint32_t* v) {
    const char* s = *p;
    uint32_t x = 0;
    int digits = 0;
    while(*s >= '0' && *s <= '9') {
        if(++digits > 3) return false;
        x = x * 10 + (uint32_t)(*s - '0');
        s++;
    }
    if(digits == 0) return false;
    *p = s;
    *v = x;
    return true;
}

uint32_t pr_marauder_parse_version(const char* s) {
    uint32_t major, minor, patch = 0;
    if(!s) return 0;
    if(*s == 'v' || *s == 'V') s++;
    if(!take_num(&s, &major)) return 0;
    if(*s != '.') return 0;
    s++;
    if(!take_num(&s, &minor)) return 0;
    if(*s == '.' && s[1] >= '0' && s[1] <= '9') {
        s++;
        if(!take_num(&s, &patch)) return 0;
    }
    if(major > 99 || minor > 99 || patch > 99) return 0;
    return major * 10000 + minor * 100 + patch;
}

void pr_marauder_parser_init(PrMarauderParser* p) {
    if(p) memset(p, 0, sizeof(*p));
}

/* ------------------------------------------------------------------ */
/* line parsers                                                       */
/* ------------------------------------------------------------------ */

/* BLE name-or-MAC value -> fills mac/name. */
static bool fill_ble_value(PrMessage* m, const char* v, size_t n) {
    if(n == 0) return false;
    if(parse_mac_exact(v, n, m->mac)) {
        m->name[0] = '\0';
        return true;
    }
    pseudo_mac_n(v, n, m->mac);
    copy_clean(m->name, sizeof(m->name), v, n);
    return true;
}

static void init_msg(PrMessage* m, PrMsgType type) {
    memset(m, 0, sizeof(*m));
    m->type = type;
}

static void set_tag(PrMessage* m, const char* tag) {
    size_t n = strlen(tag);
    if(n >= PR_TAG_MAX) n = PR_TAG_MAX - 1;
    memcpy(m->tag, tag, n);
    m->tag[n] = '\0';
}

static bool parse_ap(const char* s, size_t n, int rssi, PrMessage* out) {
    /* s = "Ch: <ch> <bssid> ESSID: <rest>" */
    size_t i = 4, st;
    int ch;
    uint8_t bssid[PR_MAC_LEN];
    char bssid_txt[18];
    const char* e;
    size_t en;

    if(!starts_with(s, n, "Ch: ")) return false;
    st = i;
    while(i < n && s[i] >= '0' && s[i] <= '9') i++;
    if(i == st || i >= n || s[i] != ' ') return false;
    if(!parse_int(s + st, i - st, &ch) || ch < 1 || ch > 196) return false;
    i++;
    if(n - i < 17 || !parse_mac_exact(s + i, 17, bssid)) return false;
    memcpy(bssid_txt, s + i, 17);
    bssid_txt[17] = '\0';
    i += 17;
    if(!starts_with(s + i, n - i, " ESSID:")) return false;
    i += 7;
    if(i < n) {
        if(s[i] != ' ') return false;
        i++;
    }
    e = s + i;
    en = n - i;

    /* strip trailing beacon interval " HH HH" (or the whole rest if it is just that) */
    if(en >= 5 && hexval(e[en - 5]) >= 0 && hexval(e[en - 4]) >= 0 && e[en - 3] == ' ' &&
       hexval(e[en - 2]) >= 0 && hexval(e[en - 1]) >= 0 && (en == 5 || e[en - 6] == ' ')) {
        en -= (en == 5) ? 5 : 6;
    }
    /* hidden network: ESSID equals the BSSID (ignoring surrounding spaces) */
    {
        const char* t = e;
        size_t tn = en;
        while(tn && is_ws(*t)) {
            t++;
            tn--;
        }
        while(tn && is_ws(t[tn - 1])) tn--;
        if(tn == 0 || (tn == 17 && eq_ci(t, bssid_txt, 17))) {
            en = 0;
        }
    }
    init_msg(out, PrMsgWap);
    memcpy(out->mac, bssid, PR_MAC_LEN);
    memcpy(out->bssid, bssid, PR_MAC_LEN);
    out->rssi = (int8_t)rssi;
    out->channel = (uint8_t)ch;
    copy_clean(out->name, sizeof(out->name), e, en);
    return true;
}

/* "<n>: sta: <mac> -> ap: <mac>"  or  "<n>: ap: <mac> -> sta: <mac>" */
static bool parse_sta(const char* s, size_t n, PrMessage* out) {
    size_t i = 0;
    bool sta_first;
    uint8_t a[PR_MAC_LEN], b[PR_MAC_LEN];

    while(i < n && s[i] >= '0' && s[i] <= '9') i++;
    if(i == 0 || i > 6 || !starts_with(s + i, n - i, ": ")) return false;
    i += 2;
    if(starts_with(s + i, n - i, "sta: ")) {
        sta_first = true;
        i += 5;
    } else if(starts_with(s + i, n - i, "ap: ")) {
        sta_first = false;
        i += 4;
    } else {
        return false;
    }
    if(n - i < 17 || !parse_mac_exact(s + i, 17, a)) return false;
    i += 17;
    if(!starts_with(s + i, n - i, " -> ")) return false;
    i += 4;
    if(starts_with(s + i, n - i, sta_first ? "ap: " : "sta: ")) i += sta_first ? 4 : 5;
    else return false;
    if(n - i != 17 || !parse_mac_exact(s + i, 17, b)) return false;

    init_msg(out, PrMsgSta);
    memcpy(out->mac, sta_first ? a : b, PR_MAC_LEN);
    memcpy(out->bssid, sta_first ? b : a, PR_MAC_LEN);
    out->rssi_unknown = true;
    return true;
}

typedef struct {
    const char* p;
    size_t n;
} Field;

static bool field_is(const Field* f, const char* lit) {
    return f->n == strlen(lit) && memcmp(f->p, lit, f->n) == 0;
}

static bool parse_rid(const char* s, size_t n, PrMessage* out) {
    Field f[MRD_MAX_RID_FIELDS];
    size_t count = 0, total = 0, start = 0;
    int rssi, ch = 0;
    int64_t v;
    uint32_t mask = 0;
    int64_t lat = 0, lon = 0, oplat = 0, oplon = 0;
    bool lat_ok, op_ok;

    for(size_t i = 0; i <= n; i++) {
        if(i == n || s[i] == ',') {
            if(count < MRD_MAX_RID_FIELDS) {
                f[count].p = s + start;
                f[count].n = i - start;
                count++;
            }
            total++;
            start = i + 1;
        }
    }
    if(total < 27 || count < 26) return false;
    if(!field_is(&f[0], "RID")) return false;
    if(field_is(&f[9], "lost")) return false;
    if(f[2].n == 0) return false;
    if(!parse_int(f[6].p, f[6].n, &rssi) || !rssi_ok(rssi)) return false;
    if(parse_int(f[5].p, f[5].n, &ch) && (ch < 0 || ch > 255)) ch = 0;
    else if(f[5].n == 0) ch = 0;
    if(f[4].n > 0 && f[4].n <= 3) {
        for(size_t i = 0; i < f[4].n; i++) {
            if(f[4].p[i] < '0' || f[4].p[i] > '9') {
                mask = 0;
                break;
            }
            mask = mask * 10 + (uint32_t)(f[4].p[i] - '0');
        }
    }

    init_msg(out, PrMsgRid);
    if(!parse_mac_exact(f[2].p, f[2].n, out->mac)) {
        pseudo_mac_n(f[2].p, f[2].n, out->mac);
    }
    copy_clean(out->rid.uas_id, sizeof(out->rid.uas_id), f[2].p, f[2].n);
    out->rssi = (int8_t)rssi;
    out->channel = (uint8_t)ch;
    out->transport = (mask & 1u) ? 'W' : (mask & 2u) ? 'N' : 'B';

    lat_ok = parse_dec_e7(f[14].p, f[14].n, &lat) && parse_dec_e7(f[15].p, f[15].n, &lon) &&
             lat >= -900000000 && lat <= 900000000 && lon >= -1800000000 && lon <= 1800000000 &&
             !(lat == 0 && lon == 0);
    if(lat_ok) {
        out->rid.has_location = true;
        out->rid.lat_e7 = (int32_t)lat;
        out->rid.lon_e7 = (int32_t)lon;
        if(field_is(&f[17], "1") && parse_dec_e7(f[16].p, f[16].n, &v)) {
            v /= 10000000; /* truncate toward zero */
            if(v > 32767) v = 32767;
            if(v < -32768) v = -32768;
            out->rid.alt_m = (int16_t)v;
        }
    }
    op_ok = parse_dec_e7(f[24].p, f[24].n, &oplat) && parse_dec_e7(f[25].p, f[25].n, &oplon) &&
            oplat >= -900000000 && oplat <= 900000000 && oplon >= -1800000000 &&
            oplon <= 1800000000 && !(oplat == 0 && oplon == 0);
    if(op_ok) {
        out->rid.has_operator = true;
        out->rid.op_lat_e7 = (int32_t)oplat;
        out->rid.op_lon_e7 = (int32_t)oplon;
    }
    return true;
}

static PrMrdLineResult parse_info(PrMarauderParser* p, const char* s, size_t n) {
    PrMarauderInfo* info = &p->info;
    if(starts_with(s, n, "Firmware: Marauder")) {
        info->seen_banner = true;
        return PrMrdLineInfo;
    }
    if(starts_with(s, n, "Version: ")) {
        char tmp[16];
        size_t i = 9, k = 0;
        uint32_t ver;
        while(i < n && is_ws(s[i])) i++;
        while(i < n && !is_ws(s[i]) && k < sizeof(tmp) - 1) tmp[k++] = s[i++];
        tmp[k] = '\0';
        ver = pr_marauder_parse_version(tmp);
        if(ver == 0) return PrMrdLineNone;
        info->version = ver;
        copy_clean(info->version_str, sizeof(info->version_str), tmp, k);
        info->seen_banner = true;
        return PrMrdLineInfo;
    }
    if(starts_with(s, n, "Hardware: ")) {
        size_t i = 10;
        while(i < n && is_ws(s[i])) i++;
        copy_clean(info->hardware, sizeof(info->hardware), s + i, n - i);
        return PrMrdLineInfo;
    }
    if(starts_with(s, n, "Bluetooth not supported")) {
        info->bt_unsupported = true;
        return PrMrdLineInfo;
    }
    return PrMrdLineNone;
}

PrMrdLineResult pr_marauder_parse_line(
    PrMarauderParser* p,
    const char* line,
    PrMrdStep step,
    PrMessage* out) {
    const char* s;
    size_t n;
    int rssi;
    size_t k;
    bool was_pending;
    (void)step; /* all formats are unambiguous; step kept for API stability */

    if(!p || !line || !out) return PrMrdLineNone;
    memset(out, 0, sizeof(*out));

    s = line;
    n = strlen(line);
    while(n && is_ws(*s)) {
        s++;
        n--;
    }
    while(n && is_ws(s[n - 1])) n--;
    if(n == 0 || s[0] == '>' || s[0] == '#') return PrMrdLineNone;

    was_pending = p->flock_pending;
    p->flock_pending = false;

    /* Flock continuation lines */
    if(was_pending && starts_with(s, n, "Name:")) {
        size_t i = 5;
        while(i < n && is_ws(s[i])) i++;
        p->flock_pending = true; /* Serial may follow */
        if(i >= n || (n - i == 3 && eq_ci(s + i, "N/A", 3))) return PrMrdLineNone;
        *out = p->flock_msg;
        copy_clean(out->name, sizeof(out->name), s + i, n - i);
        copy_clean(p->flock_msg.name, sizeof(p->flock_msg.name), s + i, n - i);
        return PrMrdLineMessage;
    }
    if(was_pending && starts_with(s, n, "Serial:")) {
        size_t i = 7;
        while(i < n && is_ws(s[i])) i++;
        if(p->flock_msg.name[0] || i >= n || (n - i == 3 && eq_ci(s + i, "N/A", 3)))
            return PrMrdLineNone;
        *out = p->flock_msg;
        copy_clean(out->name, sizeof(out->name), s + i, n - i);
        return PrMrdLineMessage;
    }

    if(parse_info(p, s, n) == PrMrdLineInfo) return PrMrdLineInfo;

    if(starts_with(s, n, "RID,")) return parse_rid(s, n, out) ? PrMrdLineMessage : PrMrdLineNone;

    if(starts_with(s, n, "Meta Device:")) {
        size_t i = 12;
        size_t t;
        if(i >= n || !is_ws(s[i])) return PrMrdLineNone;
        while(i < n && is_ws(s[i])) i++;
        k = take_rssi(s + i, n - i, &rssi);
        if(k == 0) return PrMrdLineNone;
        i += k;
        while(i < n && is_ws(s[i])) i++;
        t = n - i;
        init_msg(out, PrMsgBle);
        if(!fill_ble_value(out, s + i, t)) {
            memset(out, 0, sizeof(*out));
            return PrMrdLineNone;
        }
        out->rssi = (int8_t)rssi;
        set_tag(out, PR_TAG_MARAUDER_META);
        return PrMrdLineMessage;
    }

    if(s[0] >= '0' && s[0] <= '9') {
        /* "<n>: sta: ..." station lines start with a digit */
        if(parse_sta(s, n, out)) return PrMrdLineMessage;
        memset(out, 0, sizeof(*out));
        return PrMrdLineNone;
    }

    if(s[0] == '-') {
        size_t i;
        k = take_rssi(s, n, &rssi);
        if(k == 0) return PrMrdLineNone;
        i = k;
        while(i < n && is_ws(s[i])) i++;
        if(starts_with(s + i, n - i, "Device:")) {
            size_t j = i + 7;
            if(j >= n || !is_ws(s[j])) return PrMrdLineNone;
            while(j < n && is_ws(s[j])) j++;
            init_msg(out, PrMsgBle);
            if(!fill_ble_value(out, s + j, n - j)) {
                memset(out, 0, sizeof(*out));
                return PrMrdLineNone;
            }
            out->rssi = (int8_t)rssi;
            return PrMrdLineMessage;
        }
        if(starts_with(s + i, n - i, "Ch: ")) {
            if(parse_ap(s + i, n - i, rssi, out)) return PrMrdLineMessage;
            memset(out, 0, sizeof(*out));
            return PrMrdLineNone;
        }
        init_msg(out, PrMsgBle);
        if(parse_mac_exact(s + i, n - i, out->mac)) {
            out->rssi = (int8_t)rssi;
            set_tag(out, PR_TAG_MARAUDER_FLOCK);
            p->flock_msg = *out;
            p->flock_pending = true;
            return PrMrdLineMessage;
        }
        memset(out, 0, sizeof(*out));
        return PrMrdLineNone;
    }
    return PrMrdLineNone;
}

/* ------------------------------------------------------------------ */
/* scheduler                                                          */
/* ------------------------------------------------------------------ */

const char* pr_marauder_step_command(PrMrdStep step) {
    switch(step) {
    case PrMrdStepBle:
        return "sniffbt";
    case PrMrdStepMeta:
        return "sniffbt -t meta";
    case PrMrdStepFlock:
        return "sniffbt -t flock";
    case PrMrdStepRid:
        return "remoteid scan";
    case PrMrdStepWifi:
        return "scanall";
    default:
        return "";
    }
}

const char* pr_marauder_step_label(PrMrdStep step) {
    switch(step) {
    case PrMrdStepBle:
        return "BLE ";
    case PrMrdStepMeta:
        return "META";
    case PrMrdStepFlock:
        return "FLCK";
    case PrMrdStepRid:
        return "RID ";
    case PrMrdStepWifi:
        return "WIFI";
    default:
        return "----";
    }
}

void pr_marauder_sched_default_config(PrMarauderSchedConfig* cfg, bool want_ble, bool want_wifi) {
    if(!cfg) return;
    memset(cfg, 0, sizeof(*cfg));
    cfg->want_ble = want_ble;
    cfg->want_wifi = want_wifi;
    cfg->dwell_ms[PrMrdStepBle] = 8000;
    cfg->dwell_ms[PrMrdStepMeta] = 6000;
    cfg->dwell_ms[PrMrdStepFlock] = 4000;
    cfg->dwell_ms[PrMrdStepRid] = 8000;
    cfg->dwell_ms[PrMrdStepWifi] = 10000;
    cfg->settle_ms = 700;
    cfg->info_timeout_ms = 2500;
}

void pr_marauder_sched_init(PrMarauderSched* s, const PrMarauderSchedConfig* cfg) {
    if(!s) return;
    memset(s, 0, sizeof(*s));
    if(cfg) s->cfg = *cfg;
    else pr_marauder_sched_default_config(&s->cfg, true, true);
    s->phase = PrMrdPhaseInit;
    s->step = PrMrdStepNone;
}

static bool step_eligible(const PrMarauderSchedConfig* c, const PrMarauderInfo* info, PrMrdStep st) {
    bool bt_ok = c->want_ble && !(info && info->bt_unsupported);
    if((unsigned)st >= PrMrdStepCount || st == PrMrdStepNone) return false;
    if(c->dwell_ms[st] == 0) return false;
    switch(st) {
    case PrMrdStepBle:
    case PrMrdStepMeta:
    case PrMrdStepFlock:
        return bt_ok;
    case PrMrdStepRid:
        return info && info->version >= 11800 && (c->want_ble || c->want_wifi);
    case PrMrdStepWifi:
        return c->want_wifi;
    default:
        return false;
    }
}

/* Walk forward cyclically from the step after `cur`. Returns PrMrdStepNone if
 * nothing is eligible; *wrapped is set when the walk passed the end of the cycle. */
static PrMrdStep next_step(
    const PrMarauderSched* s,
    const PrMarauderInfo* info,
    PrMrdStep cur,
    bool* wrapped) {
    unsigned idx = ((unsigned)cur >= PrMrdStepCount) ? 0u : (unsigned)cur;
    *wrapped = false;
    for(unsigned i = 0; i < PrMrdStepCount - 1; i++) {
        idx++;
        if(idx >= PrMrdStepCount) {
            idx = PrMrdStepBle;
            *wrapped = true;
        }
        if(step_eligible(&s->cfg, info, (PrMrdStep)idx)) return (PrMrdStep)idx;
    }
    *wrapped = false;
    return PrMrdStepNone;
}

static size_t emit(char* cmd, size_t size, const char* text) {
    size_t n = strlen(text);
    if(!cmd || size < n + 2) return 0;
    memcpy(cmd, text, n);
    cmd[n] = '\n';
    cmd[n + 1] = '\0';
    return n + 1;
}

size_t pr_marauder_sched_tick(
    PrMarauderSched* s,
    const PrMarauderInfo* info,
    uint32_t now_ms,
    char* cmd,
    size_t cmd_size) {
    uint32_t elapsed;
    size_t len;
    bool wrapped;
    PrMrdStep nx;

    if(!s || !cmd || cmd_size == 0) return 0;
    cmd[0] = '\0';
    elapsed = (uint32_t)(now_ms - s->phase_start_ms);

    switch(s->phase) {
    case PrMrdPhaseInit:
        /* step == Count is the internal marker "stopscan already sent, send info next" */
        if(s->step != PrMrdStepCount) {
            len = emit(cmd, cmd_size, "stopscan");
            if(len) s->step = PrMrdStepCount;
            return len;
        }
        len = emit(cmd, cmd_size, "info");
        if(len) {
            s->step = PrMrdStepNone;
            s->phase = PrMrdPhaseInfo;
            s->phase_start_ms = now_ms;
        }
        return len;

    case PrMrdPhaseInfo:
        if(!(info && info->seen_banner) && elapsed < s->cfg.info_timeout_ms) return 0;
        /* fall through to choose the first step */
        nx = next_step(s, info, PrMrdStepNone, &wrapped);
        len = emit(cmd, cmd_size, "stopscan");
        if(len) {
            s->step = nx;
            s->phase = PrMrdPhaseSettle;
            s->phase_start_ms = now_ms;
        }
        return len;

    case PrMrdPhaseSettle:
        if(elapsed < s->cfg.settle_ms) return 0;
        if(s->step == PrMrdStepNone) {
            /* idle: nothing was eligible; re-check */
            nx = next_step(s, info, PrMrdStepNone, &wrapped);
            s->step = nx;
            s->phase_start_ms = now_ms;
            return 0;
        }
        if(!step_eligible(&s->cfg, info, s->step)) {
            /* eligibility changed while settling: re-pick */
            nx = next_step(s, info, s->step, &wrapped);
            s->step = nx;
            s->phase_start_ms = now_ms;
            return 0;
        }
        len = emit(cmd, cmd_size, pr_marauder_step_command(s->step));
        if(len) {
            s->phase = PrMrdPhaseRun;
            s->phase_start_ms = now_ms;
        }
        return len;

    case PrMrdPhaseRun:
        if(elapsed < s->cfg.dwell_ms[s->step]) return 0;
        nx = next_step(s, info, s->step, &wrapped);
        len = emit(cmd, cmd_size, "stopscan");
        if(len) {
            if(wrapped) s->cycles++;
            if(wrapped && !(info && info->seen_banner)) {
                /* The `info` banner was missed (e.g. the board was still booting):
                 * ask again once per cycle so version-gated steps (Remote ID)
                 * get enabled as soon as the version is known. "stopscan" was
                 * just sent, so resume Init at its "send info next" marker. */
                s->step = PrMrdStepCount;
                s->phase = PrMrdPhaseInit;
                s->phase_start_ms = now_ms;
                return len;
            }
            s->step = nx;
            s->phase = PrMrdPhaseSettle;
            s->phase_start_ms = now_ms;
        }
        return len;

    default:
        return 0;
    }
}

size_t pr_marauder_sched_stop(PrMarauderSched* s, char* cmd, size_t cmd_size) {
    size_t len;
    if(!s || !cmd || cmd_size == 0) return 0;
    len = emit(cmd, cmd_size, "stopscan");
    if(len) s->phase = PrMrdPhaseStopped;
    return len;
}
