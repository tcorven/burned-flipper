/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 T. Corven
 */
/* Burned - signature database implementation (see pr_signatures.h, DESIGN.md section 4). */
#include "pr_signatures.h"
#include "pr_protocol.h"

#include <stdio.h>
#include <string.h>

#define PR_SIG_LINE_MAX 160

static char lower_c(char c) {
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

static bool is_space(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

/* Trim in place; returns pointer into s. */
static char* trim(char* s) {
    size_t n;
    while(*s && is_space(*s)) s++;
    n = strlen(s);
    while(n > 0 && is_space(s[n - 1])) s[--n] = '\0';
    return s;
}

static bool tok_eq(const char* a, const char* b) {
    for(; *a && *b; a++, b++) {
        if(lower_c(*a) != lower_c(*b)) return false;
    }
    return *a == '\0' && *b == '\0';
}

static const char* const cat_tokens[PrCatCount] = {
    "NONE", "BODYCAM", "GLASSES", "VEHICLE", "DRONE", "HIDDENCAM", "ALPR"};
static const char* const cat_names[PrCatCount] = {
    "None", "Body camera", "Smart glasses", "MDT / vehicle", "Drone", "Hidden/IP camera",
    "ALPR / fixed cam"};
static const char* const cat_shorts[PrCatCount] = {
    "----", "BCAM", "GLAS", "MDT ", "DRON", "HCAM", "ALPR"};
static const char* const conf_tokens[] = {"NONE", "LOW", "MED", "HIGH"};
static const char* const type_tokens[PrSigTypeCount] = {
    "OUI", "MAC", "CID", "SVC", "NAME", "SSID", "IEOUI", "TAG"};

const char* pr_category_token(PrCategory cat) {
    return ((unsigned)cat < PrCatCount) ? cat_tokens[cat] : cat_tokens[0];
}
const char* pr_category_name(PrCategory cat) {
    return ((unsigned)cat < PrCatCount) ? cat_names[cat] : cat_names[0];
}
const char* pr_category_short(PrCategory cat) {
    return ((unsigned)cat < PrCatCount) ? cat_shorts[cat] : cat_shorts[0];
}
const char* pr_confidence_token(PrConfidence conf) {
    return ((unsigned)conf <= PrConfHigh) ? conf_tokens[conf] : conf_tokens[0];
}
const char* pr_sigtype_token(PrSigType type) {
    return ((unsigned)type < PrSigTypeCount) ? type_tokens[type] : "?";
}

void pr_sigdb_init(
    PrSignatureDb* db,
    PrSigEntry* items,
    size_t capacity,
    char* pool,
    size_t pool_capacity) {
    if(!db) return;
    db->items = items;
    db->count = 0;
    db->capacity = items ? capacity : 0;
    db->pool = pool;
    db->pool_used = 0;
    db->pool_capacity = pool ? pool_capacity : 0;
}

void pr_sigdb_clear(PrSignatureDb* db) {
    if(!db) return;
    db->count = 0;
    db->pool_used = 0;
}

/* ---- parsing ---- */

static bool parse_hex_str(const char* s, size_t max_digits, uint32_t* out) {
    uint32_t v = 0;
    size_t n = 0;
    for(; *s; s++) {
        char c = *s;
        uint32_t d;
        if(c >= '0' && c <= '9') d = (uint32_t)(c - '0');
        else if(c >= 'a' && c <= 'f') d = (uint32_t)(c - 'a' + 10);
        else if(c >= 'A' && c <= 'F') d = (uint32_t)(c - 'A' + 10);
        else return false;
        if(++n > max_digits) return false;
        v = (v << 4) | d;
    }
    if(n == 0) return false;
    *out = v;
    return true;
}

static bool parse_oui(const char* s, uint32_t* out) {
    uint8_t m[PR_MAC_LEN];
    char tmp[18];
    if(strlen(s) != 8) return false;
    /* reuse MAC parser by appending a dummy tail */
    memcpy(tmp, s, 8);
    memcpy(tmp + 8, ":00:00:00", 10);
    if(!pr_protocol_parse_mac(tmp, m)) return false;
    *out = ((uint32_t)m[0] << 16) | ((uint32_t)m[1] << 8) | m[2];
    return true;
}

static bool parse_cat(const char* s, uint8_t* out) {
    for(int c = PrCatBodycam; c < PrCatCount; c++) {
        if(tok_eq(s, cat_tokens[c])) {
            *out = (uint8_t)c;
            return true;
        }
    }
    return false;
}

static bool parse_conf(const char* s, uint8_t* out) {
    for(int c = PrConfLow; c <= PrConfHigh; c++) {
        if(tok_eq(s, conf_tokens[c])) {
            *out = (uint8_t)c;
            return true;
        }
    }
    return false;
}

static bool parse_type(const char* s, uint8_t* out) {
    for(int t = 0; t < PrSigTypeCount; t++) {
        if(tok_eq(s, type_tokens[t])) {
            *out = (uint8_t)t;
            return true;
        }
    }
    return false;
}

bool pr_sigdb_parse_line(const char* line, PrSignature* out) {
    char buf[PR_SIG_LINE_MAX];
    char* f[5];
    char* p;
    PrSignature s;
    size_t len;

    if(!line || !out) return false;
    len = strlen(line);
    if(len >= sizeof(buf)) return false;
    memcpy(buf, line, len + 1);
    p = trim(buf);
    if(*p == '\0' || *p == '#') return false;

    /* 5 fields; the label is the remainder after the 4th '|' */
    for(int i = 0; i < 4; i++) {
        char* bar = strchr(p, '|');
        if(!bar) return false;
        *bar = '\0';
        f[i] = trim(p);
        p = bar + 1;
    }
    f[4] = trim(p);

    memset(&s, 0, sizeof(s));
    if(!parse_cat(f[0], &s.category)) return false;
    if(!parse_conf(f[1], &s.confidence)) return false;
    if(!parse_type(f[2], &s.type)) return false;

    switch((PrSigType)s.type) {
    case PrSigOui:
    case PrSigIeOui:
        if(!parse_oui(f[3], &s.value)) return false;
        break;
    case PrSigMac:
        if(!pr_protocol_parse_mac(f[3], s.mac)) return false;
        break;
    case PrSigCid:
    case PrSigSvc: {
        const char* h = f[3];
        if(h[0] == '0' && (h[1] == 'x' || h[1] == 'X')) h += 2;
        if(!parse_hex_str(h, 4, &s.value)) return false;
        break;
    }
    case PrSigName:
    case PrSigSsid: {
        size_t n = strlen(f[3]);
        if(n == 0 || n >= PR_PATTERN_MAX) return false;
        for(size_t i = 0; i < n; i++) s.pattern[i] = lower_c(f[3][i]);
        s.pattern[n] = '\0';
        break;
    }
    case PrSigTag: {
        size_t n = strlen(f[3]);
        if(n == 0 || n >= PR_TAG_MAX) return false;
        for(size_t i = 0; i < n; i++) s.pattern[i] = lower_c(f[3][i]);
        s.pattern[n] = '\0';
        break;
    }
    default:
        return false;
    }

    if(f[4][0] == '\0') return false;
    {
        size_t n = strlen(f[4]);
        if(n >= PR_LABEL_MAX) n = PR_LABEL_MAX - 1;
        memcpy(s.label, f[4], n);
        s.label[n] = '\0';
    }
    *out = s;
    return true;
}

size_t pr_sigdb_format_line(const PrSignature* sig, char* buf, size_t size) {
    char val[PR_PATTERN_MAX + 20];
    int n;
    if(!sig || !buf || size == 0) return 0;
    switch((PrSigType)sig->type) {
    case PrSigOui:
    case PrSigIeOui:
        snprintf(
            val, sizeof(val), "%02X:%02X:%02X", (unsigned)((sig->value >> 16) & 0xFF),
            (unsigned)((sig->value >> 8) & 0xFF), (unsigned)(sig->value & 0xFF));
        break;
    case PrSigMac:
        pr_protocol_format_mac(sig->mac, val);
        break;
    case PrSigCid:
    case PrSigSvc:
        snprintf(val, sizeof(val), "0x%04X", (unsigned)(sig->value & 0xFFFF));
        break;
    default: {
        size_t l = 0;
        while(l < PR_PATTERN_MAX - 1 && sig->pattern[l]) l++;
        memcpy(val, sig->pattern, l);
        val[l] = '\0';
        break;
    }
    }
    n = snprintf(
        buf, size, "%s|%s|%s|%s|%.*s", pr_category_token((PrCategory)sig->category),
        pr_confidence_token((PrConfidence)sig->confidence), pr_sigtype_token((PrSigType)sig->type),
        val, (int)(PR_LABEL_MAX - 1), sig->label);
    if(n < 0 || (size_t)n >= size) {
        buf[0] = '\0';
        return 0;
    }
    return (size_t)n;
}

static bool sig_type_has_pattern(uint8_t type) {
    return type == PrSigName || type == PrSigSsid || type == PrSigTag;
}

static size_t bounded_len(const char* s, size_t max) {
    size_t n = 0;
    while(n < max && s[n]) n++;
    return n;
}

size_t pr_sig_pool_bytes(const PrSignature* sig) {
    size_t n;
    if(!sig) return 0;
    n = bounded_len(sig->label, PR_LABEL_MAX - 1) + 1;
    if(sig->type == PrSigMac) n += PR_MAC_LEN;
    else if(sig_type_has_pattern(sig->type)) n += bounded_len(sig->pattern, PR_PATTERN_MAX - 1) + 1;
    return n;
}

/*
 * Find `str` (len bytes + NUL) among strings already referenced by entries (or `extra_off`,
 * a string written during this add), else append it at *used. Returns false when full or the
 * offset would not fit. Bytes beyond pool_used are scratch until the caller commits *used.
 */
static bool pool_intern(
    PrSignatureDb* db,
    const char* str,
    size_t len,
    size_t extra_off,
    size_t* used,
    uint16_t* off) {
    for(size_t i = 0; i < db->count; i++) {
        const PrSigEntry* e = &db->items[i];
        const uint16_t cand[2] = {e->label_off, e->data_off};
        for(int k = 0; k < 2; k++) {
            if(k == 1 && !sig_type_has_pattern(e->type)) continue;
            if(strcmp(db->pool + cand[k], str) == 0) {
                *off = cand[k];
                return true;
            }
        }
    }
    if(extra_off != PR_SIG_NO_DATA && strcmp(db->pool + extra_off, str) == 0) {
        *off = (uint16_t)extra_off;
        return true;
    }
    if(*used > 0xFFFEu || len + 1 > db->pool_capacity - *used) return false;
    memcpy(db->pool + *used, str, len + 1);
    *off = (uint16_t)*used;
    *used += len + 1;
    return true;
}

bool pr_sigdb_add(PrSignatureDb* db, const PrSignature* sig) {
    PrSigEntry e;
    size_t used;
    char tmp[PR_LABEL_MAX > PR_PATTERN_MAX ? PR_LABEL_MAX : PR_PATTERN_MAX];
    size_t n;
    if(!db || !sig || !db->items || !db->pool || db->count >= db->capacity) return false;
    if(sig->type >= PrSigTypeCount) return false;

    used = db->pool_used;
    memset(&e, 0, sizeof(e));
    e.type = sig->type;
    e.category = sig->category;
    e.confidence = sig->confidence;
    e.value = sig->value;
    e.data_off = PR_SIG_NO_DATA;

    n = bounded_len(sig->label, PR_LABEL_MAX - 1);
    memcpy(tmp, sig->label, n);
    tmp[n] = '\0';
    if(!pool_intern(db, tmp, n, PR_SIG_NO_DATA, &used, &e.label_off)) return false;

    if(sig->type == PrSigMac) {
        /* raw bytes, not deduped */
        if(used > 0xFFFEu || PR_MAC_LEN > db->pool_capacity - used) return false;
        memcpy(db->pool + used, sig->mac, PR_MAC_LEN);
        e.data_off = (uint16_t)used;
        used += PR_MAC_LEN;
    } else if(sig_type_has_pattern(sig->type)) {
        n = bounded_len(sig->pattern, PR_PATTERN_MAX - 1);
        memcpy(tmp, sig->pattern, n);
        tmp[n] = '\0';
        if(!pool_intern(db, tmp, n, e.label_off, &used, &e.data_off)) return false;
    }

    db->items[db->count++] = e;
    db->pool_used = used;
    return true;
}

bool pr_sigdb_get(const PrSignatureDb* db, size_t i, PrSignature* out) {
    const PrSigEntry* e;
    if(!db || !out || !db->items || !db->pool || i >= db->count) return false;
    e = &db->items[i];
    if(e->label_off >= db->pool_used) return false;
    memset(out, 0, sizeof(*out));
    out->type = e->type;
    out->category = e->category;
    out->confidence = e->confidence;
    out->value = e->value;
    {
        size_t n = bounded_len(db->pool + e->label_off, PR_LABEL_MAX - 1);
        memcpy(out->label, db->pool + e->label_off, n);
        out->label[n] = '\0';
    }
    if(e->type == PrSigMac) {
        if(e->data_off == PR_SIG_NO_DATA || (size_t)e->data_off + PR_MAC_LEN > db->pool_used) return false;
        memcpy(out->mac, db->pool + e->data_off, PR_MAC_LEN);
    } else if(sig_type_has_pattern(e->type)) {
        size_t n;
        if(e->data_off == PR_SIG_NO_DATA || e->data_off >= db->pool_used) return false;
        n = bounded_len(db->pool + e->data_off, PR_PATTERN_MAX - 1);
        memcpy(out->pattern, db->pool + e->data_off, n);
        out->pattern[n] = '\0';
    }
    return true;
}

size_t pr_sigdb_count(const PrSignatureDb* db, PrCategory cat) {
    size_t n = 0;
    if(!db) return 0;
    for(size_t i = 0; i < db->count; i++) {
        if(cat == PrCatNone || db->items[i].category == (uint8_t)cat) n++;
    }
    return n;
}

/* ---- matching ---- */

static bool contains_ci(const char* hay, const char* needle) {
    size_t nl = strlen(needle);
    if(nl == 0) return false;
    for(; *hay; hay++) {
        size_t i = 0;
        while(i < nl && hay[i] && lower_c(hay[i]) == lower_c(needle[i])) i++;
        if(i == nl) return true;
        if(!hay[i]) return false;
    }
    return false;
}

static uint32_t mac_oui(const uint8_t* m) {
    return ((uint32_t)m[0] << 16) | ((uint32_t)m[1] << 8) | m[2];
}

/* Returns true and fills reason when `s` matches `msg`. */
static bool sig_matches(
    const PrSigEntry* s,
    const char* pool,
    const PrMessage* msg,
    char* reason,
    size_t rsize) {
    const char* pattern = (s->data_off == PR_SIG_NO_DATA) ? "" : pool + s->data_off;
    bool oui_ok = !(msg->mac[0] & 0x02) && !(msg->type == PrMsgBle && msg->addr_random);
    bool is_ble = msg->type == PrMsgBle;
    bool is_wap = msg->type == PrMsgWap;
    bool is_sta = msg->type == PrMsgSta;
    char macs[18];

    switch((PrSigType)s->type) {
    case PrSigOui:
        if(!oui_ok || mac_oui(msg->mac) != s->value) return false;
        snprintf(
            reason, rsize, "OUI %02X:%02X:%02X", (unsigned)msg->mac[0], (unsigned)msg->mac[1],
            (unsigned)msg->mac[2]);
        return true;
    case PrSigMac:
        if(s->data_off == PR_SIG_NO_DATA || memcmp(msg->mac, pool + s->data_off, PR_MAC_LEN) != 0)
            return false;
        pr_protocol_format_mac(msg->mac, macs);
        snprintf(reason, rsize, "MAC %s", macs);
        return true;
    case PrSigCid:
        if(!is_ble || !msg->has_cid || msg->cid != s->value) return false;
        snprintf(reason, rsize, "BLE company ID 0x%04X", (unsigned)msg->cid);
        return true;
    case PrSigSvc:
        if(!is_ble) return false;
        for(size_t i = 0; i < msg->uuid_count && i < PR_MAX_UUIDS; i++) {
            if(msg->uuids[i] == s->value) {
                snprintf(reason, rsize, "BLE service 0x%04X", (unsigned)msg->uuids[i]);
                return true;
            }
        }
        return false;
    case PrSigName:
        if(!is_ble || !contains_ci(msg->name, pattern)) return false;
        snprintf(reason, rsize, "Name has '%s'", pattern);
        return true;
    case PrSigSsid:
        if(!is_wap || !contains_ci(msg->name, pattern)) return false;
        snprintf(reason, rsize, "SSID has '%s'", pattern);
        return true;
    case PrSigIeOui:
        if(!is_wap) return false;
        for(size_t i = 0; i < msg->ieoui_count && i < PR_MAX_IEOUIS; i++) {
            if(msg->ieouis[i] == s->value) {
                snprintf(
                    reason, rsize, "Beacon IE %02X:%02X:%02X", (unsigned)((s->value >> 16) & 0xFF),
                    (unsigned)((s->value >> 8) & 0xFF), (unsigned)(s->value & 0xFF));
                return true;
            }
        }
        return false;
    case PrSigTag:
        if(msg->tag[0] == '\0' || !tok_eq(msg->tag, pattern)) return false;
        if(strncmp(pattern, "marauder-", 9) == 0) {
            snprintf(reason, rsize, "Marauder filter '%s'", pattern + 9);
        } else {
            snprintf(reason, rsize, "Tag '%s'", pattern);
        }
        return true;
    default:
        (void)is_sta;
        return false;
    }
}

static void set_str(char* dst, size_t size, const char* src) {
    size_t n = strlen(src);
    if(n >= size) n = size - 1;
    memcpy(dst, src, n);
    dst[n] = '\0';
}

bool pr_sigdb_match(const PrSignatureDb* db, const PrMessage* msg, PrMatch* best) {
    if(!best) return false;
    memset(best, 0, sizeof(*best));
    best->sig_index = -1;
    if(!msg) return false;

    if(msg->type == PrMsgRid) {
        best->category = PrCatDrone;
        best->confidence = PrConfHigh;
        set_str(best->label, sizeof(best->label), "Remote ID drone");
        set_str(
            best->reason,
            sizeof(best->reason),
            msg->transport == 'W'   ? "Remote ID (WiFi)" :
            msg->transport == 'N'   ? "Remote ID (NAN)" :
                                      "Remote ID (BLE)");
        return true;
    }
    if(msg->type != PrMsgBle && msg->type != PrMsgWap && msg->type != PrMsgSta) return false;
    if(!db || !db->items || !db->pool) return false;

    for(size_t i = 0; i < db->count; i++) {
        const PrSigEntry* s = &db->items[i];
        char reason[PR_REASON_MAX];
        if(s->confidence <= best->confidence) continue;
        if(!sig_matches(s, db->pool, msg, reason, sizeof(reason))) continue;
        best->category = (PrCategory)s->category;
        best->confidence = (PrConfidence)s->confidence;
        best->sig_index = (int32_t)i;
        set_str(best->label, sizeof(best->label), db->pool + s->label_off);
        set_str(best->reason, sizeof(best->reason), reason);
    }
    return best->category != PrCatNone;
}

/* ---- capabilities & coverage (DESIGN.md section 10) ---- */

static PrCapMask caps_for_type(uint8_t type) {
    switch(type) {
    case PrSigOui:
    case PrSigMac:
        return PR_CAP_WIFI | PR_CAP_BLE_ADDR;
    case PrSigCid:
    case PrSigSvc:
        return PR_CAP_BLE_FIELDS;
    case PrSigName:
        return PR_CAP_BLE;
    case PrSigSsid:
        return PR_CAP_WIFI;
    case PrSigIeOui:
        return PR_CAP_WIFI_IE;
    case PrSigTag:
        /* A Marauder verdict tag stands for raw BLE fields (company IDs /
         * service UUIDs) that the Burned FW reports directly, so the same
         * evidence is covered by either capability. */
        return PR_CAP_TAGS | PR_CAP_BLE_FIELDS;
    default:
        return 0;
    }
}

PrCapMask pr_sig_required_caps(const PrSignature* sig) {
    return sig ? caps_for_type(sig->type) : 0;
}

PrCoverage pr_sigdb_coverage(const PrSignatureDb* db, PrCategory cat, PrCapMask caps) {
    size_t total = 0, usable = 0;
    if(db) {
        for(size_t i = 0; i < db->count; i++) {
            if(db->items[i].category != (uint8_t)cat) continue;
            total++;
            if(caps & caps_for_type(db->items[i].type)) usable++;
        }
    }
    if(cat == PrCatDrone) {
        total++; /* built-in Remote ID rule */
        if(caps & PR_CAP_RID) usable++;
    }
    if(total > 0 && usable == total) return PrCoverFull;
    if(usable > 0) return PrCoverPartial;
    return PrCoverNone;
}
