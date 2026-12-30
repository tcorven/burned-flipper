/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 T. Corven
 *
 * Additional permission under GNU GPL version 3 section 7:
 * see esp32_companion/LICENSE-EXCEPTION.md
 */
// Host tests for pr_esp_parse. Build: make test
#include "pr_esp_parse.h"

#include <cstdlib>
#include <string>
#include <vector>

typedef std::vector<uint8_t> Bytes;

static int g_fail = 0;
static int g_checks = 0;

#define CHECK(cond)                                                                   \
    do {                                                                              \
        g_checks++;                                                                   \
        if(!(cond)) {                                                                 \
            g_fail++;                                                                 \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                    \
        }                                                                             \
    } while(0)

#define CHECK_STR(got, want)                                                          \
    do {                                                                              \
        g_checks++;                                                                   \
        if(std::string(got) != std::string(want)) {                                   \
            g_fail++;                                                                 \
            printf("FAIL %s:%d:\n  got:  %s\n  want: %s\n", __FILE__, __LINE__,       \
                   std::string(got).c_str(), std::string(want).c_str());              \
        }                                                                             \
    } while(0)

// ---------- builders ----------------------------------------------------------
static void put(Bytes& b, std::initializer_list<uint8_t> l) {
    b.insert(b.end(), l.begin(), l.end());
}
static void put_str(Bytes& b, const char* s) {
    while(*s) b.push_back((uint8_t)*s++);
}
static void put32(Bytes& b, int32_t v) {
    uint32_t u = (uint32_t)v;
    for(int i = 0; i < 4; i++) b.push_back((uint8_t)(u >> (8 * i)));
}
static void put16(Bytes& b, uint16_t v) {
    b.push_back((uint8_t)v);
    b.push_back((uint8_t)(v >> 8));
}

static Bytes odid_basic(const char* id) {
    Bytes m;
    put(m, {0x02, 0x12}); // type 0 / ver 2 ; id type 1 (serial), UA type 2
    size_t n = strlen(id);
    for(size_t i = 0; i < 20; i++) m.push_back(i < n ? (uint8_t)id[i] : 0);
    put(m, {0, 0, 0});
    return m;
}
static Bytes odid_location(int32_t lat, int32_t lon, uint16_t baro, uint16_t geo) {
    Bytes m;
    put(m, {0x12, 0x20, 0x00, 0x00, 0x00}); // type 1, flags, heading, speed, vspeed
    put32(m, lat);
    put32(m, lon);
    put16(m, baro);
    put16(m, geo);
    while(m.size() < 25) m.push_back(0); // pad to 25
    return m;
}
static Bytes odid_system(int32_t oplat, int32_t oplon) {
    Bytes m;
    put(m, {0x42, 0x00});
    put32(m, oplat);
    put32(m, oplon);
    while(m.size() < 25) m.push_back(0);
    return m;
}
static Bytes pack(const std::vector<Bytes>& msgs) {
    Bytes p;
    put(p, {0xF2, 25, (uint8_t)msgs.size()});
    for(const Bytes& m : msgs) p.insert(p.end(), m.begin(), m.end());
    return p;
}
static Bytes full_pack() {
    std::vector<Bytes> v;
    v.push_back(odid_basic("1581F5FKD229400000"));
    v.push_back(odid_location(407128000, -740060000, 0xFFFF, 2240)); // alt 120 m
    v.push_back(odid_system(407120000, -740050000));
    return pack(v);
}

static const uint8_t kBssid[6] = {0x60, 0x60, 0x1F, 0xAA, 0xBB, 0xCC};

static Bytes beacon_header(uint8_t fc0, const uint8_t* bssid) {
    Bytes f;
    put(f, {fc0, 0x00, 0x00, 0x00});
    put(f, {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}); // addr1 broadcast
    f.insert(f.end(), bssid, bssid + 6);          // addr2
    f.insert(f.end(), bssid, bssid + 6);          // addr3
    put(f, {0x10, 0x00});                         // seq
    for(int i = 0; i < 12; i++) f.push_back(0);   // timestamp, interval, capability
    return f;
}
static void ie(Bytes& f, uint8_t id, const Bytes& d) {
    f.push_back(id);
    f.push_back((uint8_t)d.size());
    f.insert(f.end(), d.begin(), d.end());
}
static Bytes bytes_of(const char* s) {
    Bytes b;
    put_str(b, s);
    return b;
}

static Bytes tello_beacon() {
    Bytes f = beacon_header(0x80, kBssid);
    ie(f, 0, bytes_of("TELLO-ABC123"));
    ie(f, 1, Bytes{0x82, 0x84});
    ie(f, 3, Bytes{6});
    ie(f, 221, Bytes{0x26, 0x37, 0x12, 0x01, 0x02}); // DJI
    Bytes odid{0xFA, 0x0B, 0xBC, 0x0D, 0x07};       // OUI, type, counter
    Bytes p = full_pack();
    odid.insert(odid.end(), p.begin(), p.end());
    ie(f, 221, odid);
    return f;
}

static Bytes data_frame(uint8_t fc1, const uint8_t* a1, const uint8_t* a2) {
    Bytes f;
    put(f, {0x08, fc1, 0x00, 0x00});
    f.insert(f.end(), a1, a1 + 6);
    f.insert(f.end(), a2, a2 + 6);
    put(f, {0x60, 0x60, 0x1F, 0xAA, 0xBB, 0xCC, 0x00, 0x00, 0xAA, 0xAA, 0x03});
    return f;
}

static Bytes nan_frame() {
    Bytes f;
    put(f, {0xD0, 0x00, 0x00, 0x00});
    put(f, {0x51, 0x6F, 0x9A, 0x01, 0x00, 0x00}); // addr1 NAN dest
    put(f, {0x5A, 0x01, 0x02, 0x03, 0x04, 0x05}); // addr2 (drone)
    put(f, {0x00, 0x11, 0x22, 0x33, 0x44, 0x55}); // addr3 cluster id
    put(f, {0x20, 0x00});
    put(f, {0x04, 0x09, 0x50, 0x6F, 0x9A, 0x13}); // public action, vendor, NAN SDF
    put(f, {0x03, 0x1D, 0x00, 0x88, 0x69, 0x21, 0x0D, 0x00}); // some attribute bytes
    Bytes odidhdr{0x0D}; // message counter
    f.insert(f.end(), odidhdr.begin(), odidhdr.end());
    Bytes p = full_pack();
    f.insert(f.end(), p.begin(), p.end());
    return f;
}

// ---------- tests ---------------------------------------------------------------

static void test_checksum_mac_sanitize() {
    CHECK(pr_esp_checksum("", 0) == 0);
    CHECK(pr_esp_checksum("AB", 2) == ('A' ^ 'B'));
    const char* b = "PR,HELLO,1.0.0,ESP32-S3,WB";
    CHECK(pr_esp_checksum(b, strlen(b)) == 0x6E);

    uint8_t m[6] = {0x0a, 0xbc, 0xde, 0xf0, 0x01, 0xff};
    char s[18];
    pr_fmt_mac(m, s);
    CHECK_STR(s, "0A:BC:DE:F0:01:FF");

    char d[64];
    size_t n = pr_sanitize(d, sizeof(d), "a,b*c$d", 7);
    CHECK(n == 7);
    CHECK_STR(d, "a_b_c_d");
    const char na[] = {'o', 'k', (char)0xC3, (char)0xA9, 0x01, 0x7F, 'z'};
    n = pr_sanitize(d, sizeof(d), na, sizeof(na));
    CHECK_STR(d, "ok____z");
    std::string forty(40, 'x');
    n = pr_sanitize(d, sizeof(d), forty.c_str(), 40);
    CHECK(n == 32);
    CHECK(strlen(d) == 32);
    char small[5];
    n = pr_sanitize(small, sizeof(small), "abcdefgh", 8);
    CHECK_STR(small, "abcd");
    n = pr_sanitize(d, sizeof(d), "", 0);
    CHECK(n == 0 && d[0] == 0);
}

static void test_ble() {
    // Luxottica manufacturer data + complete name
    Bytes ad;
    put(ad, {0x02, 0x01, 0x06});
    put(ad, {0x06, 0xFF, 0x53, 0x0D, 0x01, 0x02, 0x03});
    put(ad, {0x08, 0x09, 'R', 'a', 'y', '-', 'B', 'a', 'n'});
    BleEvent ev;
    CHECK(pr_parse_ble_adv(ad.data(), ad.size(), &ev));
    CHECK(ev.has_cid && ev.cid == 0x0D53);
    CHECK_STR(ev.name, "Ray-Ban");
    CHECK(ev.uuid_count == 0 && !ev.has_rid);
    uint8_t mac[6] = {0x6A, 0x11, 0x22, 0x33, 0x44, 0x55};
    memcpy(ev.mac, mac, 6);
    ev.rssi = -70;
    ev.random_addr = true;
    char line[256];
    size_t n = pr_fmt_ble(line, sizeof(line), ev);
    CHECK_STR(line, "$PR,BLE,6A:11:22:33:44:55,-70,R,0D53,-,Ray-Ban*25\n");
    CHECK(n == strlen(line));

    // UUID list incl. 0xFD5F, no name, no CID; duplicates removed
    Bytes ad2;
    put(ad2, {0x07, 0x03, 0x5F, 0xFD, 0x0A, 0x18, 0x5F, 0xFD});
    CHECK(pr_parse_ble_adv(ad2.data(), ad2.size(), &ev));
    CHECK(ev.uuid_count == 2 && ev.uuids[0] == 0xFD5F && ev.uuids[1] == 0x180A);
    CHECK(!ev.has_cid && ev.name[0] == 0);
    uint8_t mac2[6] = {0x00, 0x25, 0xDF, 0x12, 0x34, 0x56};
    memcpy(ev.mac, mac2, 6);
    ev.rssi = -61;
    ev.random_addr = false;
    pr_fmt_ble(line, sizeof(line), ev);
    CHECK_STR(line, "$PR,BLE,00:25:DF:12:34:56,-61,P,-,FD5F;180A,-*15\n");

    // max 6 UUIDs
    Bytes ad3;
    put(ad3, {0x11, 0x02});
    for(uint16_t u = 1; u <= 8; u++) put16(ad3, u);
    CHECK(pr_parse_ble_adv(ad3.data(), ad3.size(), &ev));
    CHECK(ev.uuid_count == 6);

    // complete name beats shortened name, in either order
    Bytes ad4;
    put(ad4, {0x04, 0x09, 'A', 'B', 'C', 0x03, 0x08, 'x', 'y'});
    pr_parse_ble_adv(ad4.data(), ad4.size(), &ev);
    CHECK_STR(ev.name, "ABC");
    Bytes ad5;
    put(ad5, {0x03, 0x08, 'x', 'y', 0x04, 0x09, 'A', 'B', 'C'});
    pr_parse_ble_adv(ad5.data(), ad5.size(), &ev);
    CHECK_STR(ev.name, "ABC");

    // name with comma and star is sanitized
    Bytes ad6;
    put(ad6, {0x06, 0x09, 'a', ',', 'b', '*', 'c'});
    pr_parse_ble_adv(ad6.data(), ad6.size(), &ev);
    CHECK_STR(ev.name, "a_b_c");

    // ODID service data: basic ID only
    Bytes ad7;
    Bytes basic = odid_basic("1581F5FKD229400000");
    put(ad7, {0x02, 0x01, 0x06});
    ad7.push_back((uint8_t)(1 + 2 + 1 + 1 + basic.size()));
    put(ad7, {0x16, 0xFA, 0xFF, 0x0D, 0x05});
    ad7.insert(ad7.end(), basic.begin(), basic.end());
    CHECK(pr_parse_ble_adv(ad7.data(), ad7.size(), &ev));
    CHECK(ev.has_rid && ev.rid.has_id && !ev.rid.has_loc && !ev.rid.has_op);
    CHECK_STR(ev.rid.uas_id, "1581F5FKD229400000");
    CHECK(ev.uuid_count == 1 && ev.uuids[0] == 0xFFFA);
    uint8_t mac3[6] = {0x5A, 0x01, 0x02, 0x03, 0x04, 0x05};
    memcpy(ev.mac, mac3, 6);
    ev.rssi = -80;
    ev.random_addr = true;
    pr_fmt_ble(line, sizeof(line), ev);
    CHECK_STR(line, "$PR,BLE,5A:01:02:03:04:05,-80,R,-,FFFA,-*5A\n");
    RidEvent re;
    memset(&re, 0, sizeof(re));
    memcpy(re.mac, mac3, 6);
    re.rssi = -80;
    re.transport = 'B';
    re.rid = ev.rid;
    pr_fmt_rid(line, sizeof(line), re);
    CHECK_STR(line, "$PR,RID,5A:01:02:03:04:05,-80,B,1581F5FKD229400000,-,-,-,-,-*52\n");

    // ODID service data: Location message
    Bytes loc = odid_location(407128000, -740060000, 0xFFFF, 2240);
    Bytes ad8;
    ad8.push_back((uint8_t)(1 + 2 + 1 + 1 + loc.size()));
    put(ad8, {0x16, 0xFA, 0xFF, 0x0D, 0x06});
    ad8.insert(ad8.end(), loc.begin(), loc.end());
    CHECK(pr_parse_ble_adv(ad8.data(), ad8.size(), &ev));
    CHECK(ev.has_rid && ev.rid.has_loc);
    CHECK(ev.rid.lat_e7 == 407128000 && ev.rid.lon_e7 == -740060000);
    CHECK(ev.rid.has_alt && ev.rid.alt_m == 120);

    // ODID service data carrying a full message pack
    Bytes pk = full_pack();
    Bytes ad9;
    put(ad9, {0x1E}); // placeholder, fixed below
    ad9.clear();
    ad9.push_back((uint8_t)(1 + 2 + 1 + 1 + pk.size()));
    put(ad9, {0x16, 0xFA, 0xFF, 0x0D, 0x07});
    ad9.insert(ad9.end(), pk.begin(), pk.end());
    CHECK(pr_parse_ble_adv(ad9.data(), ad9.size(), &ev));
    CHECK(ev.rid.has_id && ev.rid.has_loc && ev.rid.has_op);
    CHECK(ev.rid.op_lat_e7 == 407120000 && ev.rid.op_lon_e7 == -740050000);

    // 0xFFFA service data without app code 0x0D is not ODID
    Bytes ad10;
    put(ad10, {0x05, 0x16, 0xFA, 0xFF, 0x0C, 0x00});
    pr_parse_ble_adv(ad10.data(), ad10.size(), &ev);
    CHECK(!ev.has_rid);

    // malformed: zero-length structure ends parsing; length overrun ignored
    Bytes bad{0x00, 0x09, 0x01};
    CHECK(pr_parse_ble_adv(bad.data(), bad.size(), &ev));
    CHECK(!ev.has_cid);
    Bytes bad2{0x20, 0xFF, 0x53, 0x0D};
    CHECK(pr_parse_ble_adv(bad2.data(), bad2.size(), &ev));
    CHECK(!ev.has_cid);
    CHECK(!pr_parse_ble_adv(nullptr, 5, &ev));
    CHECK(!pr_parse_ble_adv(ad.data(), ad.size(), nullptr));

    // truncation: every prefix of every advert
    const Bytes* all[] = {&ad, &ad2, &ad3, &ad4, &ad7, &ad8, &ad9};
    for(const Bytes* a : all)
        for(size_t k = 0; k <= a->size(); k++) {
            Bytes pre(a->begin(), a->begin() + (long)k);
            pr_parse_ble_adv(pre.data(), pre.size(), &ev);
        }
    CHECK(true);
}

static void test_odid() {
    RidData r;
    memset(&r, 0, sizeof(r));
    Bytes loc = odid_location(407128000, -740060000, 2000, 0xFFFF); // baro fallback: 0 m
    CHECK(pr_odid_decode(loc.data(), loc.size(), &r));
    CHECK(r.has_loc && r.has_alt && r.alt_m == 0);
    // both altitudes unknown
    memset(&r, 0, sizeof(r));
    loc = odid_location(1, 2, 0xFFFF, 0xFFFF);
    CHECK(pr_odid_decode(loc.data(), loc.size(), &r));
    CHECK(r.has_loc && !r.has_alt);
    // lat==0 && lon==0 -> no location
    memset(&r, 0, sizeof(r));
    loc = odid_location(0, 0, 2000, 2000);
    CHECK(!pr_odid_decode(loc.data(), loc.size(), &r));
    CHECK(!r.has_loc);
    // out of range lat
    loc = odid_location(950000000, 10, 2000, 2000);
    CHECK(!pr_odid_decode(loc.data(), loc.size(), &r));
    // negative altitude: raw 1000 -> -500 m
    loc = odid_location(5, 5, 0xFFFF, 1000);
    memset(&r, 0, sizeof(r));
    pr_odid_decode(loc.data(), loc.size(), &r);
    CHECK(r.alt_m == -500);
    // unknown message type and short buffers
    Bytes m(25, 0);
    m[0] = 0x30; // type 3 (Auth) ignored
    CHECK(!pr_odid_decode(m.data(), m.size(), &r));
    CHECK(!pr_odid_decode(m.data(), 24, &r));
    // empty UAS ID
    Bytes b0(25, 0);
    b0[0] = 0x02;
    memset(&r, 0, sizeof(r));
    CHECK(!pr_odid_decode(b0.data(), b0.size(), &r));
    // UAS ID with comma is sanitized
    Bytes b1 = odid_basic("AB,CD");
    memset(&r, 0, sizeof(r));
    CHECK(pr_odid_decode(b1.data(), b1.size(), &r));
    CHECK_STR(r.uas_id, "AB_CD");
    // full 20-char id
    Bytes b2 = odid_basic("12345678901234567890");
    memset(&r, 0, sizeof(r));
    CHECK(pr_odid_decode(b2.data(), b2.size(), &r));
    CHECK(strlen(r.uas_id) == 20);
    // pack: bad size / bad count
    Bytes pk = full_pack();
    memset(&r, 0, sizeof(r));
    CHECK(pr_odid_decode(pk.data(), pk.size(), &r));
    CHECK(r.has_id && r.has_loc && r.has_op && r.lat_e7 == 407128000);
    Bytes pk2 = pk;
    pk2[1] = 24;
    memset(&r, 0, sizeof(r));
    CHECK(!pr_odid_decode(pk2.data(), pk2.size(), &r));
    pk2 = pk;
    pk2[2] = 0;
    CHECK(!pr_odid_decode(pk2.data(), pk2.size(), &r));
    pk2[2] = 10;
    CHECK(!pr_odid_decode(pk2.data(), pk2.size(), &r));
    // pack claiming more messages than present: decodes what fits
    pk2 = pk;
    pk2[2] = 9;
    memset(&r, 0, sizeof(r));
    CHECK(pr_odid_decode(pk2.data(), pk2.size(), &r));
    // all prefixes
    for(size_t k = 0; k <= pk.size(); k++) {
        Bytes pre(pk.begin(), pk.begin() + (long)k);
        memset(&r, 0, sizeof(r));
        pr_odid_decode(pre.data(), pre.size(), &r);
    }
    CHECK(!pr_odid_decode(nullptr, 3, &r));
}

static void test_wifi_beacon() {
    Bytes f = tello_beacon();
    WifiParseResult r;
    CHECK(pr_parse_wifi_frame(f.data(), f.size(), -55, 1, &r));
    CHECK(r.has_wap && !r.has_sta && r.has_rid);
    CHECK_STR(r.wap.ssid, "TELLO-ABC123");
    CHECK(r.wap.channel == 6); // DS param beats rx channel 1
    CHECK(r.wap.ieoui_count == 2 && r.wap.ieouis[0] == 0x263712 && r.wap.ieouis[1] == 0xFA0BBC);
    CHECK(memcmp(r.wap.bssid, kBssid, 6) == 0);
    char line[256];
    pr_fmt_wap(line, sizeof(line), r.wap);
    CHECK_STR(line, "$PR,WAP,60:60:1F:AA:BB:CC,-55,6,TELLO-ABC123,263712;FA0BBC*5D\n");
    CHECK(r.rid.transport == 'W');
    CHECK(r.rid.rid.has_id && r.rid.rid.has_loc && r.rid.rid.has_op);
    CHECK(r.rid.rid.lat_e7 == 407128000 && r.rid.rid.lon_e7 == -740060000);
    CHECK(r.rid.rid.alt_m == 120);
    CHECK(r.rid.rid.op_lat_e7 == 407120000 && r.rid.rid.op_lon_e7 == -740050000);
    pr_fmt_rid(line, sizeof(line), r.rid);
    CHECK_STR(line,
              "$PR,RID,60:60:1F:AA:BB:CC,-55,W,1581F5FKD229400000,407128000,-740060000,120,"
              "407120000,-740050000*58\n");

    // hidden SSID (length 0) and all-zero SSID, no DS IE -> rx channel
    Bytes h = beacon_header(0x80, kBssid);
    ie(h, 0, Bytes{});
    CHECK(pr_parse_wifi_frame(h.data(), h.size(), -90, 11, &r));
    CHECK(r.has_wap && !r.has_rid && r.wap.ssid[0] == 0 && r.wap.channel == 11);
    pr_fmt_wap(line, sizeof(line), r.wap);
    CHECK_STR(line, "$PR,WAP,60:60:1F:AA:BB:CC,-90,11,-,-*2D\n");
    Bytes h2 = beacon_header(0x80, kBssid);
    ie(h2, 0, Bytes{0, 0, 0, 0});
    CHECK(pr_parse_wifi_frame(h2.data(), h2.size(), -90, 11, &r));
    CHECK(r.wap.ssid[0] == 0);

    // probe response (subtype 5) works too
    Bytes pr = beacon_header(0x50, kBssid);
    ie(pr, 0, bytes_of("Net,1*"));
    CHECK(pr_parse_wifi_frame(pr.data(), pr.size(), -40, 3, &r));
    CHECK(r.has_wap);
    CHECK_STR(r.wap.ssid, "Net_1_");

    // vendor IE overflow: DJI IE still recorded after 4 other OUIs
    Bytes o = beacon_header(0x80, kBssid);
    ie(o, 221, Bytes{0x00, 0x50, 0xF2, 0x02});
    ie(o, 221, Bytes{0x00, 0x10, 0x18, 0x02});
    ie(o, 221, Bytes{0x00, 0x03, 0x7F, 0x01});
    ie(o, 221, Bytes{0x00, 0x0B, 0x86, 0x01});
    ie(o, 221, Bytes{0x00, 0x50, 0xF2, 0x04}); // dup
    ie(o, 221, Bytes{0x26, 0x37, 0x12, 0x01});
    CHECK(pr_parse_wifi_frame(o.data(), o.size(), -50, 1, &r));
    CHECK(r.wap.ieoui_count == 4 && r.wap.ieouis[3] == 0x263712);

    // multicast BSSID rejected; non-zero version rejected; non-ODID type 0x0D wrong OUI
    Bytes mc = f;
    mc[16] = 0x01;
    CHECK(!pr_parse_wifi_frame(mc.data(), mc.size(), -1, 1, &r));
    Bytes ver = f;
    ver[0] |= 1;
    CHECK(!pr_parse_wifi_frame(ver.data(), ver.size(), -1, 1, &r));

    // truncated at every length
    for(size_t k = 0; k <= f.size(); k++) {
        Bytes pre(f.begin(), f.begin() + (long)k);
        pr_parse_wifi_frame(pre.data(), pre.size(), -1, 1, &r);
    }
    for(size_t k = 0; k <= o.size(); k++) {
        Bytes pre(o.begin(), o.begin() + (long)k);
        pr_parse_wifi_frame(pre.data(), pre.size(), -1, 1, &r);
    }
    CHECK(!pr_parse_wifi_frame(nullptr, 100, -1, 1, &r));
    CHECK(!pr_parse_wifi_frame(f.data(), f.size(), -1, 1, nullptr));
}

static void test_wifi_data_nan() {
    uint8_t sta[6] = {0x02, 0x11, 0x22, 0x33, 0x44, 0x55};
    Bytes d = data_frame(0x01, kBssid, sta); // ToDS=1
    WifiParseResult r;
    CHECK(pr_parse_wifi_frame(d.data(), d.size(), -48, 6, &r));
    CHECK(r.has_sta && !r.has_wap && !r.has_rid);
    CHECK(memcmp(r.sta.mac, sta, 6) == 0 && memcmp(r.sta.bssid, kBssid, 6) == 0);
    CHECK(r.sta.channel == 6 && r.sta.rssi == -48);
    char line[256];
    pr_fmt_sta(line, sizeof(line), r.sta);
    CHECK_STR(line, "$PR,STA,02:11:22:33:44:55,-48,6,60:60:1F:AA:BB:CC*0A\n");

    // FromDS (AP -> client) and WDS (both) and none: skipped
    Bytes d2 = data_frame(0x02, kBssid, sta);
    CHECK(!pr_parse_wifi_frame(d2.data(), d2.size(), -48, 6, &r));
    Bytes d3 = data_frame(0x03, kBssid, sta);
    CHECK(!pr_parse_wifi_frame(d3.data(), d3.size(), -48, 6, &r));
    Bytes d4 = data_frame(0x00, kBssid, sta);
    CHECK(!pr_parse_wifi_frame(d4.data(), d4.size(), -48, 6, &r));
    // multicast addr2 skipped
    uint8_t mc[6] = {0x01, 0x00, 0x5E, 0x00, 0x00, 0xFB};
    Bytes d5 = data_frame(0x01, kBssid, mc);
    CHECK(!pr_parse_wifi_frame(d5.data(), d5.size(), -48, 6, &r));
    // minimum-length data frame (16 bytes) is enough
    Bytes d6(d.begin(), d.begin() + 16);
    CHECK(pr_parse_wifi_frame(d6.data(), d6.size(), -48, 6, &r) && r.has_sta);
    // control frame ignored
    Bytes c{0xB4, 0x00, 0, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20};
    CHECK(!pr_parse_wifi_frame(c.data(), c.size(), -1, 1, &r));

    // NAN action frame -> RID 'N'
    Bytes n = nan_frame();
    CHECK(pr_parse_wifi_frame(n.data(), n.size(), -77, 6, &r));
    CHECK(r.has_rid && !r.has_wap && !r.has_sta && r.rid.transport == 'N');
    uint8_t dm[6] = {0x5A, 0x01, 0x02, 0x03, 0x04, 0x05};
    CHECK(memcmp(r.rid.mac, dm, 6) == 0 && r.rid.rssi == -77);
    CHECK(r.rid.rid.has_id && r.rid.rid.has_loc && r.rid.rid.has_op);
    CHECK_STR(r.rid.rid.uas_id, "1581F5FKD229400000");
    CHECK(r.rid.rid.lat_e7 == 407128000 && r.rid.rid.alt_m == 120);
    // wrong destination address -> ignored
    Bytes n2 = n;
    n2[4] = 0x52;
    CHECK(!pr_parse_wifi_frame(n2.data(), n2.size(), -77, 6, &r));
    // no pack inside -> nothing
    Bytes n3(n.begin(), n.begin() + 40);
    CHECK(!pr_parse_wifi_frame(n3.data(), n3.size(), -77, 6, &r));

    for(size_t k = 0; k <= n.size(); k++) {
        Bytes pre(n.begin(), n.begin() + (long)k);
        pr_parse_wifi_frame(pre.data(), pre.size(), -1, 6, &r);
    }
    for(size_t k = 0; k <= d.size(); k++) {
        Bytes pre(d.begin(), d.begin() + (long)k);
        pr_parse_wifi_frame(pre.data(), pre.size(), -1, 6, &r);
    }
    CHECK(true);
}

static void test_formatters() {
    char line[256];
    CHECK(pr_fmt_hello(line, sizeof(line), "1.0.0", "ESP32-S3", "WB") == 31);
    CHECK_STR(line, "$PR,HELLO,1.0.0,ESP32-S3,WB*6E\n");
    pr_fmt_stat(line, sizeof(line), 12, 345, 6789, 2);
    CHECK_STR(line, "$PR,STAT,12,345,6789,2*3F\n");

    RidEvent re;
    memset(&re, 0, sizeof(re));
    uint8_t m[6] = {0x5A, 0x01, 0x02, 0x03, 0x04, 0x05};
    memcpy(re.mac, m, 6);
    re.rssi = -80;
    re.transport = 'B';
    re.rid.has_id = true;
    strcpy(re.rid.uas_id, "1581F5FKD229400000");
    re.rid.has_loc = true;
    re.rid.lat_e7 = 407128000;
    re.rid.lon_e7 = -740060000;
    re.rid.has_alt = true;
    re.rid.alt_m = 120;
    re.rid.has_op = true;
    re.rid.op_lat_e7 = 407120000;
    re.rid.op_lon_e7 = -740050000;
    pr_fmt_rid(line, sizeof(line), re);
    CHECK_STR(line,
              "$PR,RID,5A:01:02:03:04:05,-80,B,1581F5FKD229400000,407128000,-740060000,120,"
              "407120000,-740050000*47\n");
    // the checksum is "XOR of bytes between $ and *" - recompute independently
    {
        std::string s(line);
        size_t star = s.find('*');
        uint8_t x = 0;
        for(size_t i = 1; i < star; i++) x ^= (uint8_t)s[i];
        char hex[4];
        snprintf(hex, sizeof(hex), "%02X", x);
        CHECK_STR(s.substr(star + 1, 2), hex);
    }

    // unknown pieces -> '-'
    re.rid.has_loc = false;
    re.rid.has_op = false;
    pr_fmt_rid(line, sizeof(line), re);
    CHECK_STR(line, "$PR,RID,5A:01:02:03:04:05,-80,B,1581F5FKD229400000,-,-,-,-,-*52\n");

    // no alt but location -> alt '-'
    re.rid.has_loc = true;
    re.rid.has_alt = false;
    pr_fmt_rid(line, sizeof(line), re);
    CHECK(strstr(line, ",407128000,-740060000,-,-,-*") != nullptr);

    // overflow protection
    char tiny[10];
    CHECK(pr_fmt_stat(tiny, sizeof(tiny), 1, 2, 3, 4) == 0);
    CHECK(pr_fmt_hello(nullptr, 0, "a", "b", "c") == 0);

    // worst-case lengths stay <= 255
    BleEvent b;
    memset(&b, 0, sizeof(b));
    b.has_cid = true;
    b.cid = 0xFFFF;
    b.uuid_count = 6;
    for(int i = 0; i < 6; i++) b.uuids[i] = 0xFFFF;
    pr_sanitize(b.name, sizeof(b.name), std::string(40, 'n').c_str(), 40);
    size_t n = pr_fmt_ble(line, sizeof(line), b);
    CHECK(n > 0 && n <= 256);
    CHECK(line[n - 1] == '\n');
}

static void test_commands() {
    PrCommand c;
    CHECK(pr_parse_command("$PR,CMD,START,A", &c) && c.type == PR_CMD_START && c.mode == 'A');
    CHECK(pr_parse_command("$PR,CMD,START,B\r\n", &c) && c.mode == 'B');
    CHECK(pr_parse_command("$PR,CMD,START,W\n", &c) && c.mode == 'W');
    CHECK(pr_parse_command("$PR,CMD,STOP", &c) && c.type == PR_CMD_STOP);
    CHECK(pr_parse_command("$PR,CMD,PING", &c) && c.type == PR_CMD_PING);
    // with checksum, computed independently
    char buf[64];
    const char* bodies[] = {"$PR,CMD,START,A", "$PR,CMD,STOP", "$PR,CMD,PING"};
    for(const char* b : bodies) {
        uint8_t x = pr_esp_checksum(b + 1, strlen(b) - 1);
        snprintf(buf, sizeof(buf), "%s*%02X\n", b, x);
        CHECK(pr_parse_command(buf, &c));
        snprintf(buf, sizeof(buf), "%s*%02x", b, x); // lower-case hex tolerated
        CHECK(pr_parse_command(buf, &c));
        snprintf(buf, sizeof(buf), "%s*%02X", b, (unsigned)(x ^ 1));
        CHECK(!pr_parse_command(buf, &c) && c.type == PR_CMD_NONE);
    }
    CHECK(!pr_parse_command("$PR,CMD,START,X", &c));
    CHECK(!pr_parse_command("$PR,CMD,START,", &c));
    CHECK(!pr_parse_command("$PR,CMD,START,AB", &c));
    CHECK(!pr_parse_command("$PR,CMD,START", &c));
    CHECK(!pr_parse_command("$PR,CMD,STOPX", &c));
    CHECK(!pr_parse_command("$PR,CMD,PING,1", &c));
    CHECK(!pr_parse_command("PR,CMD,PING", &c));
    CHECK(!pr_parse_command("$PR,HELLO,1.0.0,ESP32,W", &c));
    CHECK(!pr_parse_command("$PR,CMD,PING*", &c));
    CHECK(!pr_parse_command("$PR,CMD,PING*ZZ", &c));
    CHECK(!pr_parse_command("", &c));
    CHECK(!pr_parse_command("$", &c));
    CHECK(!pr_parse_command(nullptr, &c));
    CHECK(!pr_parse_command("$PR,CMD,PING", nullptr));
    std::string longs = "$PR,CMD,PING" + std::string(200, 'x');
    CHECK(!pr_parse_command(longs.c_str(), &c));
}

static void test_dedup() {
    PrDedup d(1000);
    PrDedupKey a, b;
    memset(&a, 0, sizeof(a));
    memset(&b, 0, sizeof(b));
    a.mac[5] = 1;
    a.type = PR_LT_BLE;
    b = a;
    b.type = PR_LT_WAP; // same MAC, other line type: independent
    CHECK(d.shouldEmit(a, 0));
    CHECK(!d.shouldEmit(a, 10));
    CHECK(!d.shouldEmit(a, 999));
    CHECK(d.shouldEmit(b, 500));
    CHECK(d.shouldEmit(a, 1000));
    CHECK(!d.shouldEmit(a, 1999));
    CHECK(d.shouldEmit(a, 2000));
    // millis() wraparound
    PrDedup w(1000);
    CHECK(w.shouldEmit(a, 0xFFFFFF00u));
    CHECK(!w.shouldEmit(a, 0xFFFFFF10u));
    CHECK(w.shouldEmit(a, 0x00000400u));

    // zero interval: always emit
    PrDedup z(0);
    CHECK(z.shouldEmit(a, 5));
    CHECK(z.shouldEmit(a, 5));

    // LRU: fill 64, touch key 0, add a 65th -> key 1 (oldest untouched) evicted
    PrDedup l(1000);
    uint32_t t = 0;
    for(int i = 0; i < PrDedup::kSize; i++) {
        PrDedupKey k;
        memset(&k, 0, sizeof(k));
        k.mac[4] = (uint8_t)i;
        k.type = PR_LT_STA;
        CHECK(l.shouldEmit(k, t));
        t += 1;
    }
    PrDedupKey k0;
    memset(&k0, 0, sizeof(k0));
    k0.type = PR_LT_STA;
    CHECK(!l.shouldEmit(k0, t++)); // refreshes last_seen of entry 0
    PrDedupKey knew;
    memset(&knew, 0, sizeof(knew));
    knew.mac[3] = 9;
    knew.type = PR_LT_STA;
    CHECK(l.shouldEmit(knew, t++)); // evicts entry 1
    PrDedupKey k1 = k0;
    k1.mac[4] = 1;
    CHECK(l.shouldEmit(k1, t++));   // was evicted -> new again (evicts entry 2)
    CHECK(!l.shouldEmit(k0, t++));  // entry 0 survived (still within interval)
    l.clear();
    CHECK(l.shouldEmit(k0, t));
}

int main() {
    test_checksum_mac_sanitize();
    test_ble();
    test_odid();
    test_wifi_beacon();
    test_wifi_data_nan();
    test_formatters();
    test_commands();
    test_dedup();
    printf("%d checks, %d failures\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
