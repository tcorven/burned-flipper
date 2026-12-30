/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 T. Corven
 */
/* Host unit tests for the Burned hit log formatter. Build/run: make test */
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pr_hitlog.h"

static int g_checks = 0, g_fail = 0, g_tests = 0;
#define CHECK(c) \
    do { \
        g_checks++; \
        if(!(c)) { \
            g_fail++; \
            printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); \
        } \
    } while(0)
#define CHECK_STR(got, want) \
    do { \
        g_checks++; \
        if(strcmp((got), (want)) != 0) { \
            g_fail++; \
            printf("  FAIL %s:%d:\n   got:  [%s]\n   want: [%s]\n", __FILE__, __LINE__, (got), (want)); \
        } \
    } while(0)
#define RUN(f) \
    do { \
        int before = g_fail; \
        g_tests++; \
        f(); \
        printf("%s %s\n", g_fail == before ? "ok  " : "FAIL", #f); \
    } while(0)

static PrHitMeta meta(bool safe) {
    PrHitMeta m;
    memset(&m, 0, sizeof(m));
    strcpy(m.time, "2026-11-24 21:58:03");
    m.event = "NEW";
    m.backend = "Marauder";
    m.safe_mode = safe;
    return m;
}

static PrDevice dev(PrSource src, PrCategory cat, PrConfidence conf, const char* label, const char* reason, const char* name) {
    PrDevice d;
    memset(&d, 0, sizeof(d));
    d.used = true;
    static const uint8_t mac[6] = {0xAA, 0xBB, 0xCC, 0x01, 0x02, 0x03};
    memcpy(d.mac, mac, 6);
    d.source = src;
    d.category = cat;
    d.confidence = conf;
    strncpy(d.label, label, sizeof(d.label) - 1);
    strncpy(d.reason, reason, sizeof(d.reason) - 1);
    strncpy(d.name, name, sizeof(d.name) - 1);
    d.rssi_known = true;
    d.rssi_last = -62;
    return d;
}

static void fmt(char* out, size_t n, const PrHitMeta* m, const PrDevice* d) {
    size_t len = pr_hitlog_format_row(out, n, m, d);
    CHECK(len > 0);
    CHECK(len == strlen(out));
    CHECK(out[len - 1] == '\n');
}

static void test_header(void) {
    CHECK_STR(
        pr_hitlog_header,
        "time,event,category,confidence,label,reason,source,mac,name,rssi,channel,lat,lon,backend");
}

static void test_sources(void) {
    char b[PR_HITLOG_ROW_MAX];
    PrHitMeta m = meta(false);
    PrDevice d = dev(PrSrcBle, PrCatBodycam, PrConfHigh, "Axon bodycam", "BLE name axon", "Axon Body 4");
    fmt(b, sizeof(b), &m, &d);
    CHECK_STR(b, "2026-11-24 21:58:03,NEW,Body camera,HIGH,Axon bodycam,BLE name axon,BLE,AA:BB:CC:01:02:03,Axon Body 4,-62,,,,Marauder\n");

    d = dev(PrSrcWifiAp, PrCatHiddenCam, PrConfLow, "IP cam", "SSID", "CAM-1");
    d.channel = 6;
    m.event = "UPGRADE";
    m.backend = "Burned FW";
    fmt(b, sizeof(b), &m, &d);
    CHECK_STR(b, "2026-11-24 21:58:03,UPGRADE,Hidden/IP camera,LOW,IP cam,SSID,WiFi AP,AA:BB:CC:01:02:03,CAM-1,-62,6,,,Burned FW\n");

    d = dev(PrSrcWifiSta, PrCatVehicle, PrConfMed, "Router", "OUI", "");
    m.backend = "Demo";
    fmt(b, sizeof(b), &m, &d);
    CHECK(strstr(b, ",MED,Router,OUI,WiFi client,AA:BB:CC:01:02:03,,-62,,,,Demo\n") != NULL);

    d = dev(PrSrcRemoteId, PrCatDrone, PrConfHigh, "Drone", "Remote ID", "1581F4XYZ");
    fmt(b, sizeof(b), &m, &d);
    CHECK(strstr(b, ",Remote ID,AA:BB:CC:01:02:03,1581F4XYZ,-62,,,,Demo\n") != NULL);
}

static void test_safe_mode(void) {
    char b[PR_HITLOG_ROW_MAX];
    PrHitMeta m = meta(true);
    PrDevice d = dev(PrSrcRemoteId, PrCatDrone, PrConfHigh, "Drone", "RID", "ID1");
    d.has_rid = true;
    d.rid.has_location = true;
    d.rid.lat_e7 = 407128000;
    d.rid.lon_e7 = -740060000;
    fmt(b, sizeof(b), &m, &d);
    CHECK(strstr(b, "AA:BB:CC:xx:xx:xx") != NULL);
    CHECK(strstr(b, "01:02:03") == NULL);
    CHECK(strstr(b, "40.7128") == NULL);
    CHECK(strstr(b, "74.006") == NULL);
    CHECK(strstr(b, ",ID1,-62,,,,Marauder\n") != NULL);
    m.safe_mode = false;
    fmt(b, sizeof(b), &m, &d);
    CHECK(strstr(b, ",ID1,-62,,40.7128000,-74.0060000,Marauder\n") != NULL);
}

static void test_unknown_fields(void) {
    char b[PR_HITLOG_ROW_MAX];
    PrHitMeta m = meta(false);
    PrDevice d = dev(PrSrcWifiSta, PrCatVehicle, PrConfMed, "R", "x", "n");
    d.rssi_known = false;
    d.rssi_last = -50; /* must be ignored */
    d.channel = 0;
    fmt(b, sizeof(b), &m, &d);
    CHECK(strstr(b, ",n,,,,,Marauder\n") != NULL);
    d.rssi_known = true;
    d.rssi_last = 0;
    fmt(b, sizeof(b), &m, &d);
    CHECK(strstr(b, ",n,0,,,,Marauder\n") != NULL);
}

static void rid_loc(int32_t lat, int32_t lon, const char* want_lat, const char* want_lon) {
    char b[PR_HITLOG_ROW_MAX], want[64];
    PrHitMeta m = meta(false);
    PrDevice d = dev(PrSrcRemoteId, PrCatDrone, PrConfHigh, "D", "r", "u");
    d.has_rid = true;
    d.rid.has_location = true;
    d.rid.lat_e7 = lat;
    d.rid.lon_e7 = lon;
    fmt(b, sizeof(b), &m, &d);
    snprintf(want, sizeof(want), ",%s,%s,Marauder\n", want_lat, want_lon);
    CHECK(strstr(b, want) != NULL);
    if(!strstr(b, want)) printf("   row: %s", b);
}

static void test_latlon(void) {
    rid_loc(407128000, -740060000, "40.7128000", "-74.0060000");
    rid_loc(1, -1, "0.0000001", "-0.0000001");
    rid_loc(-5000000, 5000000, "-0.5000000", "0.5000000");
    rid_loc(0, 0, "0.0000000", "0.0000000");
    rid_loc(900000000, 1800000000, "90.0000000", "180.0000000");
    rid_loc(-900000000, -1800000000, "-90.0000000", "-180.0000000");
    rid_loc(INT32_MAX, INT32_MIN, "214.7483647", "-214.7483648");
    rid_loc(123456789, -987654321, "12.3456789", "-98.7654321");
    /* has_rid but no location, or location without has_rid: empty */
    char b[PR_HITLOG_ROW_MAX];
    PrHitMeta m = meta(false);
    PrDevice d = dev(PrSrcRemoteId, PrCatDrone, PrConfHigh, "D", "r", "u");
    d.has_rid = true;
    d.rid.has_location = false;
    d.rid.lat_e7 = 5;
    fmt(b, sizeof(b), &m, &d);
    CHECK(strstr(b, ",u,-62,,,,Marauder\n") != NULL);
    d.has_rid = false;
    d.rid.has_location = true;
    fmt(b, sizeof(b), &m, &d);
    CHECK(strstr(b, ",u,-62,,,,Marauder\n") != NULL);
}

static void put(const char* s, const char* want) {
    char b[128];
    size_t end = pr_csv_put_text(b, sizeof(b) - 1, 0, s);
    b[end] = '\0';
    CHECK_STR(b, want);
}

static void test_quoting(void) {
    put("plain", "plain");
    put("", "");
    put("a,b", "\"a,b\"");
    put("say \"hi\"", "\"say \"\"hi\"\"\"");
    put("l1\nl2", "\"l1\nl2\"");
    put("l1\r\nl2", "\"l1\r\nl2\"");
    put("x\"", "\"x\"\"\"");
    put("mid=eq+plus-minus@at", "mid=eq+plus-minus@at");
}

static void test_injection(void) {
    put("=1+1", "'=1+1");
    put("+1", "'+1");
    put("-1", "'-1");
    put("@SUM(A1)", "'@SUM(A1)");
    put("\tx", "'\tx");
    put("\rx", "\"'\rx\""); /* CR forces quoting as well */
    put("=HYPERLINK(\"x\")", "\"'=HYPERLINK(\"\"x\"\")\"");
    put("=a,b", "\"'=a,b\"");

    char b[PR_HITLOG_ROW_MAX];
    PrHitMeta m = meta(false);
    PrDevice d = dev(PrSrcWifiAp, PrCatHiddenCam, PrConfLow, "-label", "+reason", "=HYPERLINK(\"x\")");
    d.channel = 11;
    d.rssi_last = -62;
    fmt(b, sizeof(b), &m, &d);
    CHECK(strstr(b, ",\"'=HYPERLINK(\"\"x\"\")\",-62,11,,,Marauder\n") != NULL);
    CHECK(strstr(b, ",'-label,'+reason,") != NULL);
    /* numeric fields never prefixed */
    CHECK(strstr(b, ",'-62") == NULL);
    /* meta text fields are escaped too */
    m.backend = "=evil";
    fmt(b, sizeof(b), &m, &d);
    CHECK(strstr(b, ",11,,,'=evil\n") != NULL);
}

static void test_overflow(void) {
    char ref[PR_HITLOG_ROW_MAX];
    PrHitMeta m = meta(false);
    PrDevice d = dev(PrSrcRemoteId, PrCatDrone, PrConfHigh, "Label, with comma", "Reason \"q\"", "=name");
    d.has_rid = true;
    d.rid.has_location = true;
    d.rid.lat_e7 = -123456789;
    d.rid.lon_e7 = 987654321;
    d.channel = 149;
    size_t need = pr_hitlog_format_row(ref, sizeof(ref), &m, &d);
    CHECK(need > 0 && need + 1 < sizeof(ref));
    for(size_t n = 0; n <= need; n++) {
        char* b = malloc(n ? n : 1); /* exact size: ASan catches any overrun */
        if(n) memset(b, 'Z', n);
        size_t r = pr_hitlog_format_row(b, n, &m, &d);
        CHECK(r == 0);
        if(n) CHECK(b[0] == '\0');
        free(b);
    }
    char* b = malloc(need + 1);
    size_t r = pr_hitlog_format_row(b, need + 1, &m, &d);
    CHECK(r == need);
    CHECK(strcmp(b, ref) == 0);
    free(b);

    /* worst case: max-length hostile fields must fit PR_HITLOG_ROW_MAX */
    PrDevice w;
    memset(&w, 0, sizeof(w));
    memset(w.label, '"', PR_LABEL_MAX - 1);
    memset(w.reason, '"', PR_REASON_MAX - 1);
    memset(w.name, '"', PR_NAME_MAX - 1);
    w.has_rid = true;
    w.rid.has_location = true;
    w.rid.lat_e7 = INT32_MIN;
    w.rid.lon_e7 = INT32_MIN;
    w.rssi_known = true;
    w.rssi_last = -128;
    w.channel = 255;
    w.category = PrCatHiddenCam;
    w.confidence = PrConfMed;
    w.source = PrSrcWifiSta;
    m.backend = "Burned FW";
    char big[PR_HITLOG_ROW_MAX];
    CHECK(pr_hitlog_format_row(big, sizeof(big), &m, &w) > 0);
    CHECK(strlen(big) < PR_HITLOG_ROW_MAX);

    /* put_text overflow marker */
    char tb[4];
    CHECK(pr_csv_put_text(tb, sizeof(tb), 0, "abcdef") == sizeof(tb));
    CHECK(pr_csv_put_text(tb, sizeof(tb), sizeof(tb), "a") == sizeof(tb));
}

static void test_drop(void) {
    CHECK(pr_hitlog_rows_to_drop(0, 0) == 0);
    CHECK(pr_hitlog_rows_to_drop(0, 1) == 0);
    CHECK(pr_hitlog_rows_to_drop(99, 1) == 0);
    CHECK(pr_hitlog_rows_to_drop(100, 0) == 0);
    CHECK(pr_hitlog_rows_to_drop(100, 1) == 1);
    CHECK(pr_hitlog_rows_to_drop(100, 16) == 16);
    CHECK(pr_hitlog_rows_to_drop(60, 40) == 0);
    CHECK(pr_hitlog_rows_to_drop(60, 41) == 1);
    CHECK(pr_hitlog_rows_to_drop(90, 16) == 6);
    CHECK(pr_hitlog_rows_to_drop(100, 100) == 100);
    CHECK(pr_hitlog_rows_to_drop(100, 150) == 100);
    CHECK(pr_hitlog_rows_to_drop(50, 150) == 50);
    CHECK(pr_hitlog_rows_to_drop(0, 200) == 0);
}

int main(void) {
    RUN(test_header);
    RUN(test_sources);
    RUN(test_safe_mode);
    RUN(test_unknown_fields);
    RUN(test_latlon);
    RUN(test_quoting);
    RUN(test_injection);
    RUN(test_overflow);
    RUN(test_drop);
    printf("%d tests, %d checks, %d failures\n", g_tests, g_checks, g_fail);
    return g_fail ? 1 : 0;
}
