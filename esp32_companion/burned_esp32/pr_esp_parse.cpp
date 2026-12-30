/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 T. Corven
 *
 * Additional permission under GNU GPL version 3 section 7:
 * see esp32_companion/LICENSE-EXCEPTION.md
 */
/* Burned ESP32 companion - pure C++ parsing / formatting layer. */
#include "pr_esp_parse.h"

/* ======================================================================== */
/* small helpers                                                            */
/* ======================================================================== */

static inline uint16_t rd16(const uint8_t* p) {
    return (uint16_t)(p[0] | (p[1] << 8));
}

static inline int32_t rd32s(const uint8_t* p) {
    uint32_t u = (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
                 ((uint32_t)p[3] << 24);
    return (int32_t)u;
}

uint8_t pr_esp_checksum(const char* data, size_t len) {
    uint8_t x = 0;
    for(size_t i = 0; i < len; i++) x ^= (uint8_t)data[i];
    return x;
}

void pr_fmt_mac(const uint8_t mac[6], char out[18]) {
    static const char hex[] = "0123456789ABCDEF";
    size_t o = 0;
    for(int i = 0; i < 6; i++) {
        out[o++] = hex[mac[i] >> 4];
        out[o++] = hex[mac[i] & 0x0F];
        if(i < 5) out[o++] = ':';
    }
    out[o] = '\0';
}

size_t pr_sanitize(char* dst, size_t dstsize, const char* src, size_t srclen) {
    if(!dst || dstsize == 0) return 0;
    size_t limit = dstsize - 1;
    if(limit > PR_E_STR_LEN) limit = PR_E_STR_LEN;
    size_t n = 0;
    if(src) {
        for(size_t i = 0; i < srclen && n < limit; i++) {
            uint8_t c = (uint8_t)src[i];
            if(c < 0x20 || c > 0x7E || c == ',' || c == '*' || c == '$') c = '_';
            dst[n++] = (char)c;
        }
    }
    dst[n] = '\0';
    return n;
}

static bool mac_is_multicast(const uint8_t* m) {
    return (m[0] & 0x01) != 0;
}

/* ======================================================================== */
/* Open Drone ID (ASTM F3411)                                               */
/* ======================================================================== */

bool pr_odid_decode_message(const uint8_t* msg, size_t len, RidData* rid) {
    if(!msg || !rid || len < PR_ODID_MSG_LEN) return false;
    uint8_t type = msg[0] >> 4;
    switch(type) {
    case 0: { /* Basic ID: byte1 = id type/UA type, bytes 2..21 = UAS ID */
        size_t n = 0;
        while(n < 20 && msg[2 + n] != 0) n++;
        while(n > 0 && msg[2 + n - 1] == ' ') n--; /* trim padding */
        if(n == 0) return false;
        pr_sanitize(rid->uas_id, sizeof(rid->uas_id), (const char*)(msg + 2), n);
        rid->has_id = true;
        return true;
    }
    case 1: { /* Location/Vector: lat@5 lon@9 (int32 LE), baro alt@13, geo alt@15 */
        int32_t lat = rd32s(msg + 5);
        int32_t lon = rd32s(msg + 9);
        if(lat == 0 && lon == 0) return false; /* "unknown" per spec */
        if(lat < -900000000 || lat > 900000000 || lon < -1800000000 || lon > 1800000000)
            return false;
        rid->has_loc = true;
        rid->lat_e7 = lat;
        rid->lon_e7 = lon;
        uint16_t geo = rd16(msg + 15);
        uint16_t baro = rd16(msg + 13);
        uint16_t raw = 0xFFFF;
        if(geo != 0xFFFF) raw = geo; /* prefer geodetic */
        else if(baro != 0xFFFF) raw = baro;
        if(raw != 0xFFFF) {
            /* metres = raw * 0.5 - 1000 (integer part) */
            rid->alt_m = (int16_t)((int32_t)raw / 2 - 1000);
            rid->has_alt = true;
        }
        return true;
    }
    case 4: { /* System: operator lat@2 lon@6 */
        int32_t lat = rd32s(msg + 2);
        int32_t lon = rd32s(msg + 6);
        if(lat == 0 && lon == 0) return false;
        if(lat < -900000000 || lat > 900000000 || lon < -1800000000 || lon > 1800000000)
            return false;
        rid->has_op = true;
        rid->op_lat_e7 = lat;
        rid->op_lon_e7 = lon;
        return true;
    }
    default: return false;
    }
}

bool pr_odid_decode_pack(const uint8_t* p, size_t len, RidData* rid) {
    if(!p || !rid || len < 3 + PR_ODID_MSG_LEN) return false;
    if((p[0] >> 4) != 0x0F) return false;
    if(p[1] != PR_ODID_MSG_LEN) return false;
    uint8_t count = p[2];
    if(count < 1 || count > 9) return false;
    bool any = false;
    for(uint8_t i = 0; i < count; i++) {
        size_t off = 3 + (size_t)i * PR_ODID_MSG_LEN;
        if(off + PR_ODID_MSG_LEN > len) break; /* truncated: keep what we have */
        if(pr_odid_decode_message(p + off, PR_ODID_MSG_LEN, rid)) any = true;
    }
    return any;
}

bool pr_odid_decode(const uint8_t* p, size_t len, RidData* rid) {
    if(!p || len == 0) return false;
    if((p[0] >> 4) == 0x0F) return pr_odid_decode_pack(p, len, rid);
    return pr_odid_decode_message(p, len, rid);
}

/* ======================================================================== */
/* BLE advertising data                                                     */
/* ======================================================================== */

static void ble_add_uuid(BleEvent* ev, uint16_t u) {
    for(uint8_t i = 0; i < ev->uuid_count; i++)
        if(ev->uuids[i] == u) return;
    if(ev->uuid_count < PR_E_MAX_UUIDS) ev->uuids[ev->uuid_count++] = u;
}

bool pr_parse_ble_adv(const uint8_t* ad, size_t len, BleEvent* ev) {
    if(!ev) return false;
    memset(ev, 0, sizeof(*ev));
    if(!ad) return false;

    bool have_complete_name = false;
    size_t pos = 0;
    while(pos < len) {
        size_t l = ad[pos]; /* length of type + data */
        if(l == 0) break;   /* padding / end of significant data */
        if(pos + 1 + l > len) break; /* truncated structure */
        uint8_t type = ad[pos + 1];
        const uint8_t* d = ad + pos + 2;
        size_t dl = l - 1;

        switch(type) {
        case 0xFF: /* manufacturer specific: company ID little endian */
            if(dl >= 2 && !ev->has_cid) {
                ev->has_cid = true;
                ev->cid = rd16(d);
            }
            break;
        case 0x02: /* incomplete 16-bit UUID list */
        case 0x03: /* complete 16-bit UUID list */
            for(size_t i = 0; i + 2 <= dl; i += 2) ble_add_uuid(ev, rd16(d + i));
            break;
        case 0x16: /* service data, 16-bit UUID */
            if(dl >= 2) {
                uint16_t u = rd16(d);
                ble_add_uuid(ev, u);
                /* ASTM F3411 Open Drone ID: UUID 0xFFFA, app code 0x0D, counter, message */
                if(u == 0xFFFA && dl >= 4 && d[2] == 0x0D) {
                    RidData tmp;
                    memset(&tmp, 0, sizeof(tmp));
                    if(pr_odid_decode(d + 4, dl - 4, &tmp)) {
                        /* merge in case of several service-data structures */
                        if(tmp.has_id) {
                            ev->rid.has_id = true;
                            memcpy(ev->rid.uas_id, tmp.uas_id, sizeof(tmp.uas_id));
                        }
                        if(tmp.has_loc) {
                            ev->rid.has_loc = true;
                            ev->rid.lat_e7 = tmp.lat_e7;
                            ev->rid.lon_e7 = tmp.lon_e7;
                            ev->rid.has_alt = tmp.has_alt;
                            ev->rid.alt_m = tmp.alt_m;
                        }
                        if(tmp.has_op) {
                            ev->rid.has_op = true;
                            ev->rid.op_lat_e7 = tmp.op_lat_e7;
                            ev->rid.op_lon_e7 = tmp.op_lon_e7;
                        }
                        ev->has_rid = true;
                    }
                }
            }
            break;
        case 0x08: /* shortened local name */
            if(!have_complete_name && ev->name[0] == '\0')
                pr_sanitize(ev->name, sizeof(ev->name), (const char*)d, dl);
            break;
        case 0x09: /* complete local name (preferred) */
            if(!have_complete_name) {
                pr_sanitize(ev->name, sizeof(ev->name), (const char*)d, dl);
                have_complete_name = true;
            }
            break;
        default: break;
        }
        pos += 1 + l;
    }
    return true;
}

/* ======================================================================== */
/* 802.11                                                                   */
/* ======================================================================== */

static const uint8_t kNanDest[6] = {0x51, 0x6F, 0x9A, 0x01, 0x00, 0x00};

static void wap_add_ieoui(WapEvent* w, uint32_t oui) {
    for(uint8_t i = 0; i < w->ieoui_count; i++)
        if(w->ieouis[i] == oui) return;
    if(w->ieoui_count < PR_E_MAX_IEOUIS) {
        w->ieouis[w->ieoui_count++] = oui;
    } else if(oui == 0x263712 || oui == 0xFA0BBC) {
        /* DJI / ASD-STAN IEs are what we care about: never lose them to
         * common vendor IEs (WMM, WPS, ...) that fill the 4 slots first. */
        w->ieouis[PR_E_MAX_IEOUIS - 1] = oui;
    }
}

static bool all_zero(const uint8_t* p, size_t n) {
    for(size_t i = 0; i < n; i++)
        if(p[i] != 0) return false;
    return true;
}

bool pr_parse_wifi_frame(const uint8_t* f, size_t len, int8_t rssi, uint8_t rx_channel,
                         WifiParseResult* out) {
    if(!out) return false;
    memset(out, 0, sizeof(*out));
    if(!f || len < 16) return false; /* need FC, dur, addr1, addr2 at least */

    uint8_t fc0 = f[0], fc1 = f[1];
    if((fc0 & 0x03) != 0) return false; /* protocol version must be 0 */
    uint8_t type = (fc0 >> 2) & 0x03;
    uint8_t subtype = fc0 >> 4;
    const uint8_t* addr1 = f + 4;
    const uint8_t* addr2 = f + 10;

    if(type == 2) { /* data frame */
        bool to_ds = (fc1 & 0x01) != 0;
        bool from_ds = (fc1 & 0x02) != 0;
        if(to_ds && !from_ds && !mac_is_multicast(addr2)) {
            out->has_sta = true;
            memcpy(out->sta.mac, addr2, 6);
            memcpy(out->sta.bssid, addr1, 6);
            out->sta.rssi = rssi;
            out->sta.channel = rx_channel;
            return true;
        }
        return false;
    }

    if(type != 0) return false; /* control / extension: ignore */
    if(len < 24) return false;
    const uint8_t* addr3 = f + 16;

    if(subtype == 8 || subtype == 5) { /* beacon / probe response */
        if(len < 36) return false;
        if(mac_is_multicast(addr3)) return false; /* BSSID must be unicast */
        WapEvent* w = &out->wap;
        memcpy(w->bssid, addr3, 6);
        w->rssi = rssi;
        w->channel = rx_channel;

        RidData rid;
        memset(&rid, 0, sizeof(rid));
        bool have_rid = false;

        size_t p = 36; /* 24 header + 12 fixed (timestamp, interval, capability) */
        while(p + 2 <= len) {
            uint8_t id = f[p];
            size_t l = f[p + 1];
            if(p + 2 + l > len) break; /* truncated IE */
            const uint8_t* d = f + p + 2;
            if(id == 0) { /* SSID */
                if(l == 0 || all_zero(d, l)) {
                    w->ssid[0] = '\0'; /* hidden */
                } else {
                    pr_sanitize(w->ssid, sizeof(w->ssid), (const char*)d, l);
                }
            } else if(id == 3) { /* DS Parameter Set: current channel */
                if(l >= 1 && d[0] >= 1 && d[0] <= 14) w->channel = d[0];
            } else if(id == 221 && l >= 4) { /* vendor specific: OUI(3) type(1) ... */
                uint32_t oui = ((uint32_t)d[0] << 16) | ((uint32_t)d[1] << 8) | d[2];
                wap_add_ieoui(w, oui);
                /* ASD-STAN / ASTM Remote ID over beacon: type 0x0D, counter, message pack */
                if(oui == 0xFA0BBC && d[3] == 0x0D && l >= 5) {
                    if(pr_odid_decode(d + 5, l - 5, &rid)) have_rid = true;
                }
            }
            p += 2 + l;
        }
        out->has_wap = true;
        if(have_rid) {
            out->has_rid = true;
            memcpy(out->rid.mac, addr2, 6);
            out->rid.rssi = rssi;
            out->rid.transport = 'W';
            out->rid.rid = rid;
        }
        return true;
    }

    if(subtype == 13) { /* Action: NAN service discovery carrying Remote ID */
        if(memcmp(addr1, kNanDest, 6) != 0) return false;
        if(mac_is_multicast(addr2)) return false;
        /* Locate the message pack heuristically: 0xFx, 0x19, count 1..9. */
        for(size_t i = 24; i + 3 + PR_ODID_MSG_LEN <= len; i++) {
            if((f[i] >> 4) == 0x0F && f[i + 1] == PR_ODID_MSG_LEN && f[i + 2] >= 1 &&
               f[i + 2] <= 9) {
                RidData rid;
                memset(&rid, 0, sizeof(rid));
                if(pr_odid_decode_pack(f + i, len - i, &rid)) {
                    out->has_rid = true;
                    memcpy(out->rid.mac, addr2, 6);
                    out->rid.rssi = rssi;
                    out->rid.transport = 'N';
                    out->rid.rid = rid;
                    return true;
                }
            }
        }
        return false;
    }
    return false;
}

/* ======================================================================== */
/* line formatting                                                          */
/* ======================================================================== */

/* Tiny bounded string builder. Never writes past `cap`. */
struct Out {
    char* b;
    size_t cap;
    size_t n;
    bool ok;
};

static void out_init(Out* o, char* buf, size_t size) {
    o->b = buf;
    o->cap = size;
    o->n = 0;
    o->ok = (buf != nullptr && size > 0);
    if(o->ok) buf[0] = '\0';
}

static void out_str(Out* o, const char* s) {
    if(!o->ok) return;
    size_t l = strlen(s);
    if(o->n + l + 1 > o->cap) {
        o->ok = false;
        return;
    }
    memcpy(o->b + o->n, s, l + 1);
    o->n += l;
}

static void out_i32(Out* o, int32_t v) {
    char t[16];
    snprintf(t, sizeof(t), "%ld", (long)v);
    out_str(o, t);
}

static void out_u32(Out* o, uint32_t v) {
    char t[16];
    snprintf(t, sizeof(t), "%lu", (unsigned long)v);
    out_str(o, t);
}

static void out_hex(Out* o, uint32_t v, int digits) {
    char t[12];
    snprintf(t, sizeof(t), "%0*lX", digits, (unsigned long)v);
    out_str(o, t);
}

static void out_mac(Out* o, const uint8_t* mac) {
    char t[18];
    pr_fmt_mac(mac, t);
    out_str(o, t);
}

/* Field text: empty -> "-" (the caller passes already-sanitized text). */
static void out_text(Out* o, const char* s) {
    out_str(o, (s && s[0]) ? s : "-");
}

/* Append "*HH\n" and return total length (0 on overflow). */
static size_t out_seal(Out* o) {
    if(!o->ok) return 0;
    if(o->n < 2 || o->n > PR_E_LINE_MAX - 3) return 0;
    uint8_t x = pr_esp_checksum(o->b + 1, o->n - 1); /* after '$' */
    char t[6];
    snprintf(t, sizeof(t), "*%02X\n", (unsigned)x);
    out_str(o, t);
    return o->ok ? o->n : 0;
}

size_t pr_fmt_hello(char* buf, size_t size, const char* fw, const char* chip, const char* caps) {
    Out o;
    out_init(&o, buf, size);
    out_str(&o, "$PR,HELLO,");
    out_text(&o, fw);
    out_str(&o, ",");
    out_text(&o, chip);
    out_str(&o, ",");
    out_text(&o, caps);
    return out_seal(&o);
}

size_t pr_fmt_ble(char* buf, size_t size, const BleEvent& ev) {
    Out o;
    out_init(&o, buf, size);
    out_str(&o, "$PR,BLE,");
    out_mac(&o, ev.mac);
    out_str(&o, ",");
    out_i32(&o, ev.rssi);
    out_str(&o, ev.random_addr ? ",R," : ",P,");
    if(ev.has_cid) out_hex(&o, ev.cid, 4);
    else out_str(&o, "-");
    out_str(&o, ",");
    if(ev.uuid_count == 0) {
        out_str(&o, "-");
    } else {
        for(uint8_t i = 0; i < ev.uuid_count && i < PR_E_MAX_UUIDS; i++) {
            if(i) out_str(&o, ";");
            out_hex(&o, ev.uuids[i], 4);
        }
    }
    out_str(&o, ",");
    out_text(&o, ev.name);
    return out_seal(&o);
}

size_t pr_fmt_wap(char* buf, size_t size, const WapEvent& ev) {
    Out o;
    out_init(&o, buf, size);
    out_str(&o, "$PR,WAP,");
    out_mac(&o, ev.bssid);
    out_str(&o, ",");
    out_i32(&o, ev.rssi);
    out_str(&o, ",");
    out_u32(&o, ev.channel);
    out_str(&o, ",");
    out_text(&o, ev.ssid);
    out_str(&o, ",");
    if(ev.ieoui_count == 0) {
        out_str(&o, "-");
    } else {
        for(uint8_t i = 0; i < ev.ieoui_count && i < PR_E_MAX_IEOUIS; i++) {
            if(i) out_str(&o, ";");
            out_hex(&o, ev.ieouis[i] & 0xFFFFFF, 6);
        }
    }
    return out_seal(&o);
}

size_t pr_fmt_sta(char* buf, size_t size, const StaEvent& ev) {
    Out o;
    out_init(&o, buf, size);
    out_str(&o, "$PR,STA,");
    out_mac(&o, ev.mac);
    out_str(&o, ",");
    out_i32(&o, ev.rssi);
    out_str(&o, ",");
    out_u32(&o, ev.channel);
    out_str(&o, ",");
    out_mac(&o, ev.bssid);
    return out_seal(&o);
}

size_t pr_fmt_rid(char* buf, size_t size, const RidEvent& ev) {
    const RidData& r = ev.rid;
    Out o;
    out_init(&o, buf, size);
    out_str(&o, "$PR,RID,");
    out_mac(&o, ev.mac);
    out_str(&o, ",");
    out_i32(&o, ev.rssi);
    out_str(&o, ",");
    {
        char t[2] = {(ev.transport == 'B' || ev.transport == 'W' || ev.transport == 'N')
                         ? ev.transport
                         : 'W',
                     0};
        out_str(&o, t);
    }
    out_str(&o, ",");
    out_text(&o, r.has_id ? r.uas_id : "");
    out_str(&o, ",");
    if(r.has_loc) out_i32(&o, r.lat_e7); else out_str(&o, "-");
    out_str(&o, ",");
    if(r.has_loc) out_i32(&o, r.lon_e7); else out_str(&o, "-");
    out_str(&o, ",");
    if(r.has_loc && r.has_alt) out_i32(&o, r.alt_m); else out_str(&o, "-");
    out_str(&o, ",");
    if(r.has_op) out_i32(&o, r.op_lat_e7); else out_str(&o, "-");
    out_str(&o, ",");
    if(r.has_op) out_i32(&o, r.op_lon_e7); else out_str(&o, "-");
    return out_seal(&o);
}

size_t pr_fmt_stat(char* buf, size_t size, uint32_t uptime_s, uint32_t ble, uint32_t wifi,
                   uint32_t dropped) {
    Out o;
    out_init(&o, buf, size);
    out_str(&o, "$PR,STAT,");
    out_u32(&o, uptime_s);
    out_str(&o, ",");
    out_u32(&o, ble);
    out_str(&o, ",");
    out_u32(&o, wifi);
    out_str(&o, ",");
    out_u32(&o, dropped);
    return out_seal(&o);
}

/* ======================================================================== */
/* command parser                                                           */
/* ======================================================================== */

static int hexval(char c) {
    if(c >= '0' && c <= '9') return c - '0';
    if(c >= 'A' && c <= 'F') return c - 'A' + 10;
    if(c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

bool pr_parse_command(const char* line, PrCommand* out) {
    if(!out) return false;
    out->type = PR_CMD_NONE;
    out->mode = 0;
    if(!line) return false;

    char buf[96];
    size_t n = 0;
    while(*line == ' ' || *line == '\t') line++;
    while(line[n] && line[n] != '\r' && line[n] != '\n') {
        if(n + 1 >= sizeof(buf)) return false; /* too long to be a command */
        buf[n] = line[n];
        n++;
    }
    while(n > 0 && (buf[n - 1] == ' ' || buf[n - 1] == '\t')) n--;
    buf[n] = '\0';

    if(n < 2 || buf[0] != '$') return false;

    /* optional checksum */
    char* star = strchr(buf, '*');
    if(star) {
        if(strlen(star) != 3) return false;
        int h = hexval(star[1]), l = hexval(star[2]);
        if(h < 0 || l < 0) return false;
        uint8_t want = (uint8_t)((h << 4) | l);
        uint8_t got = pr_esp_checksum(buf + 1, (size_t)(star - buf) - 1);
        if(want != got) return false;
        *star = '\0';
    }

    if(strncmp(buf, "$PR,CMD,", 8) != 0) return false;
    const char* rest = buf + 8;
    if(strcmp(rest, "STOP") == 0) {
        out->type = PR_CMD_STOP;
        return true;
    }
    if(strcmp(rest, "PING") == 0) {
        out->type = PR_CMD_PING;
        return true;
    }
    if(strncmp(rest, "START,", 6) == 0 && rest[6] && rest[7] == '\0') {
        char m = rest[6];
        if(m >= 'a' && m <= 'z') m = (char)(m - 'a' + 'A');
        if(m == 'A' || m == 'B' || m == 'W') {
            out->type = PR_CMD_START;
            out->mode = m;
            return true;
        }
    }
    return false;
}

/* ======================================================================== */
/* dedup                                                                    */
/* ======================================================================== */

PrDedup::PrDedup(uint32_t interval_ms) : interval_(interval_ms) {
    clear();
}

void PrDedup::clear() {
    memset(e_, 0, sizeof(e_));
}

bool PrDedup::shouldEmit(const PrDedupKey& key, uint32_t now_ms) {
    int victim = 0;
    uint32_t victim_age = 0;
    bool have_free = false;
    for(int i = 0; i < kSize; i++) {
        Entry& e = e_[i];
        if(!e.used) {
            if(!have_free) {
                victim = i;
                have_free = true;
            }
            continue;
        }
        if(e.key.type == key.type && memcmp(e.key.mac, key.mac, 6) == 0) {
            e.last_seen = now_ms;
            if(now_ms - e.last_emit >= interval_) {
                e.last_emit = now_ms;
                return true;
            }
            return false;
        }
        uint32_t age = now_ms - e.last_seen; /* wrap-safe */
        if(!have_free && age >= victim_age) {
            victim_age = age;
            victim = i;
        }
    }
    Entry& v = e_[victim];
    v.used = true;
    v.key = key;
    v.last_emit = now_ms;
    v.last_seen = now_ms;
    return true;
}
