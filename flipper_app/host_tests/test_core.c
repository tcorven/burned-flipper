/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 T. Corven
 */
/* Host unit tests for Burned core. Build/run: make test */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pr_protocol.h"
#include "pr_signatures.h"
#include "pr_tracker.h"
#include "sigfile.h"

static int g_checks = 0, g_fail = 0, g_tests = 0;
#define CHECK(c) \
    do { \
        g_checks++; \
        if(!(c)) { \
            g_fail++; \
            printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); \
        } \
    } while(0)
#define CHECK_STR(a, b) \
    do { \
        g_checks++; \
        if(strcmp((a), (b)) != 0) { \
            g_fail++; \
            printf("  FAIL %s:%d: \"%s\" != \"%s\"\n", __FILE__, __LINE__, (a), (b)); \
        } \
    } while(0)
#define RUN(f) \
    do { \
        int before = g_fail; \
        g_tests++; \
        f(); \
        printf("%s %s\n", g_fail == before ? "ok  " : "FAIL", #f); \
    } while(0)

/* seal helper: build line in buf, strip the trailing '\n' */
static void sealed(char* buf, size_t size, const char* body) {
    size_t n;
    snprintf(buf, size, "%s", body);
    n = pr_protocol_seal_line(buf, size);
    if(n > 0 && buf[n - 1] == '\n') buf[n - 1] = '\0';
}

static bool parse(const char* body, PrMessage* m) {
    char b[400];
    sealed(b, sizeof(b), body);
    return pr_protocol_parse_line(b, m);
}

static PrSignatureDb g_db;

static void load_db(void) {
    sigfile_free(&g_db);
    if(sigfile_load(&g_db, SIGFILE_DEFAULT, NULL) == 0) {
        printf("  cannot load %s\n", SIGFILE_DEFAULT);
        exit(2);
    }
}

static PrMessage ble(const char* mac, int rssi, bool rnd) {
    PrMessage m;
    memset(&m, 0, sizeof(m));
    m.type = PrMsgBle;
    pr_protocol_parse_mac(mac, m.mac);
    m.rssi = (int8_t)rssi;
    m.addr_random = rnd;
    return m;
}

/* ---------------- protocol ---------------- */

static void test_checksum_seal_command(void) {
    CHECK(pr_protocol_checksum("AB", 2) == ('A' ^ 'B'));
    CHECK(pr_protocol_checksum("", 0) == 0);
    CHECK(pr_protocol_checksum(NULL, 5) == 0);

    char b[64];
    strcpy(b, "$PR,CMD,PING");
    size_t n = pr_protocol_seal_line(b, sizeof(b));
    CHECK(n == strlen(b));
    CHECK(b[n - 1] == '\n');
    CHECK(b[n - 4] == '*');
    uint8_t cs = pr_protocol_checksum("PR,CMD,PING", 11);
    char hx[3];
    snprintf(hx, sizeof(hx), "%02X", (unsigned)cs);
    CHECK(b[n - 3] == hx[0] && b[n - 2] == hx[1]);

    char small[16];
    strcpy(small, "$PR,CMD,PING");
    CHECK(pr_protocol_seal_line(small, sizeof(small)) == 0);
    strcpy(small, "PR,CMD");
    CHECK(pr_protocol_seal_line(small, sizeof(small)) == 0);
    CHECK(pr_protocol_seal_line(NULL, 10) == 0);

    n = pr_protocol_build_command(b, sizeof(b), "START", "A");
    CHECK(n > 0 && strncmp(b, "$PR,CMD,START,A*", 16) == 0 && b[n - 1] == '\n');
    char line[64];
    snprintf(line, sizeof(line), "%.*s", (int)(n - 1), b);
    PrMessage m;
    CHECK(!pr_protocol_parse_line(line, &m)); /* CMD is Flipper->ESP, unknown to parser */
    n = pr_protocol_build_command(b, sizeof(b), "STOP", NULL);
    CHECK(n > 0 && strncmp(b, "$PR,CMD,STOP*", 13) == 0);
    CHECK(pr_protocol_build_command(b, 8, "START", "A") == 0);
    CHECK(pr_protocol_build_command(NULL, 8, "START", "A") == 0);
    CHECK(pr_protocol_build_command(b, sizeof(b), NULL, "A") == 0);
}

static void test_mac(void) {
    uint8_t m[6];
    char s[18];
    CHECK(pr_protocol_parse_mac("aa:bb:cc:dd:ee:ff", m));
    CHECK(m[0] == 0xAA && m[5] == 0xFF);
    pr_protocol_format_mac(m, s);
    CHECK_STR(s, "AA:BB:CC:DD:EE:FF");
    CHECK(pr_protocol_parse_mac("01-02-03-04-05-06", m));
    CHECK(m[2] == 3);
    CHECK(!pr_protocol_parse_mac("01:02:03:04:05", m));
    CHECK(!pr_protocol_parse_mac("01:02:03:04:05:0G", m));
    CHECK(!pr_protocol_parse_mac("01:02:03:04:05:06:", m));
    CHECK(!pr_protocol_parse_mac("0102.0304.0506.00", m));
    CHECK(!pr_protocol_parse_mac("", m));
    CHECK(!pr_protocol_parse_mac(NULL, m));
}

static void test_examples(void) {
    PrMessage m;
    CHECK(parse("$PR,HELLO,1.0.0,ESP32-S3,WB", &m));
    CHECK(m.type == PrMsgHello);
    CHECK_STR(m.fw_version, "1.0.0");
    CHECK_STR(m.chip, "ESP32-S3");
    CHECK_STR(m.caps, "WB");

    CHECK(parse("$PR,BLE,00:25:DF:12:34:56,-61,P,-,-,-", &m));
    CHECK(m.type == PrMsgBle && m.rssi == -61 && !m.addr_random && !m.has_cid);
    CHECK(m.uuid_count == 0 && m.name[0] == 0 && m.mac[0] == 0x00 && m.mac[2] == 0xDF);

    CHECK(parse("$PR,BLE,6A:11:22:33:44:55,-70,R,0D53,FD5F,-", &m));
    CHECK(m.addr_random && m.has_cid && m.cid == 0x0D53 && m.uuid_count == 1 && m.uuids[0] == 0xFD5F);

    CHECK(parse("$PR,BLE,01:02:03:04:05:06,-70,P,01ab,FD5F;FFFA;1;2;3;4;5;6;7,My Name", &m));
    CHECK(m.cid == 0x01AB && m.uuid_count == PR_MAX_UUIDS && m.uuids[1] == 0xFFFA);
    CHECK_STR(m.name, "My Name");

    CHECK(parse("$PR,WAP,60:60:1F:AA:BB:CC,-55,6,TELLO-ABC123,263712", &m));
    CHECK(m.type == PrMsgWap && m.channel == 6 && m.ieoui_count == 1 && m.ieouis[0] == 0x263712);
    CHECK_STR(m.name, "TELLO-ABC123");
    CHECK(parse("$PR,WAP,60:60:1F:AA:BB:CC,-55,11,-,263712;FA0BBC;000000;111111;222222", &m));
    CHECK(m.ieoui_count == PR_MAX_IEOUIS && m.ieouis[1] == 0xFA0BBC && m.name[0] == 0 && m.channel == 11);

    CHECK(parse("$PR,STA,AA:BB:CC:00:11:22,-48,1,B8:A4:4F:01:02:03", &m));
    CHECK(m.type == PrMsgSta && m.bssid[0] == 0xB8 && m.channel == 1);

    CHECK(parse(
        "$PR,RID,5A:01:02:03:04:05,-80,B,1581F5FKD229400000,407128000,-740060000,120,407120000,-740050000",
        &m));
    CHECK(m.type == PrMsgRid && m.transport == 'B' && m.rid.has_location);
    CHECK(m.rid.lat_e7 == 407128000 && m.rid.lon_e7 == -740060000 && m.rid.alt_m == 120);
    CHECK(m.rid.has_operator && m.rid.op_lat_e7 == 407120000 && m.rid.op_lon_e7 == -740050000);
    CHECK_STR(m.rid.uas_id, "1581F5FKD229400000");
    CHECK(parse("$PR,RID,5A:01:02:03:04:05,-80,N,-,-,-,-,-,-", &m));
    CHECK(m.transport == 'N' && !m.rid.has_location && !m.rid.has_operator && m.rid.uas_id[0] == 0);
    CHECK(parse("$PR,RID,5A:01:02:03:04:05,-80,W,ABC,1,2,-,-,-", &m));
    CHECK(m.rid.has_location && m.rid.alt_m == 0 && !m.rid.has_operator);

    CHECK(parse("$PR,STAT,120,3456,7890,2", &m));
    CHECK(m.type == PrMsgStat && m.uptime_s == 120 && m.ble_seen == 3456 && m.wifi_seen == 7890 && m.dropped == 2);
    CHECK(parse("$PR,STAT,4294967295,0,0,0", &m));
    CHECK(m.uptime_s == 4294967295u);
}

static void test_checksum_forms(void) {
    PrMessage m;
    char b[200];
    CHECK(pr_protocol_parse_line("$PR,STAT,1,2,3,4", &m)); /* no checksum */
    CHECK(pr_protocol_parse_line("$PR,STAT,1,2,3,4\r\n", &m)); /* tolerate CRLF */
    sealed(b, sizeof(b), "$PR,STAT,1,2,3,4");
    CHECK(pr_protocol_parse_line(b, &m));
    /* lower-case hex */
    for(char* p = strrchr(b, '*'); *p; p++)
        if(*p >= 'A' && *p <= 'F') *p = (char)(*p - 'A' + 'a');
    CHECK(pr_protocol_parse_line(b, &m));
    /* bad checksum */
    sealed(b, sizeof(b), "$PR,STAT,1,2,3,4");
    char* st = strrchr(b, '*');
    st[1] = (st[1] == '0') ? '1' : '0';
    CHECK(!pr_protocol_parse_line(b, &m));
    CHECK(m.type == PrMsgNone);
    CHECK(!pr_protocol_parse_line("$PR,STAT,1,2,3,4*", &m));
    CHECK(!pr_protocol_parse_line("$PR,STAT,1,2,3,4*Z", &m));
    CHECK(!pr_protocol_parse_line("$PR,STAT,1,2,3,4*123", &m));
    CHECK(!pr_protocol_parse_line("$PR,STAT,1,2,3,4*GG", &m));
}

static void test_malformed(void) {
    PrMessage m;
    const char* bad[] = {
        "",
        "$",
        "PR,STAT,1,2,3,4",
        "$PX,STAT,1,2,3,4",
        "$PR",
        "$PR,",
        "$PR,NOPE,1,2",
        "$PR,STAT,1,2,3",
        "$PR,STAT,1,2,3,4,5",
        "$PR,STAT,a,2,3,4",
        "$PR,STAT,-1,2,3,4",
        "$PR,STAT,4294967296,2,3,4",
        "$PR,HELLO,1.0.0,ESP32",
        "$PR,BLE,00:25:DF:12:34:56,-61,P,-,-",
        "$PR,BLE,00:25:DF:12:34:56,-61,X,-,-,-",
        "$PR,BLE,00:25:DF:12:34:56,-61,P,12345,-,-",
        "$PR,BLE,00:25:DF:12:34:56,-61,P,-,ZZZZ,-",
        "$PR,BLE,00:25:DF:12:34:56,-61,P,-,FD5F;;,-",
        "$PR,BLE,00:25:DF:12:34,-61,P,-,-,-",
        "$PR,BLE,00:25:DF:12:34:56,-129,P,-,-,-",
        "$PR,BLE,00:25:DF:12:34:56,128,P,-,-,-",
        "$PR,BLE,00:25:DF:12:34:56,-,P,-,-,-",
        "$PR,BLE,00:25:DF:12:34:56,12x,P,-,-,-",
        "$PR,WAP,60:60:1F:AA:BB:CC,-55,201,X,-",
        "$PR,WAP,60:60:1F:AA:BB:CC,-55,-1,X,-,-",
        "$PR,WAP,60:60:1F:AA:BB:CC,-55,6,X,12345",
        "$PR,WAP,60:60:1F:AA:BB:CC,-55,6,X,GGGGGG,-",
        "$PR,STA,AA:BB:CC:00:11:22,-48,1,B8:A4:4F:01:02",
        "$PR,RID,5A:01:02:03:04:05,-80,X,ID,1,2,3,4,5",
        "$PR,RID,5A:01:02:03:04:05,-80,B,ID,x,2,3,4,5",
        "$PR,RID,5A:01:02:03:04:05,-80,B,ID,999999999,2,3,4,5",
        "$PR,RID,5A:01:02:03:04:05,-80,B,ID,1,2,40000,4,5",
        "garbage garbage garbage",
        "$$$$$$$$,,,,,,,",
        "$PR,,,,,,,,,,,,,,,,,,,,,,,,",
        "$PR,STAT,1,2,3,4*12*34",
    };
    for(size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        m.type = PrMsgStat;
        if(pr_protocol_parse_line(bad[i], &m)) {
            printf("  unexpectedly parsed: %s\n", bad[i]);
            CHECK(false);
        } else {
            CHECK(m.type == PrMsgNone);
        }
    }
    CHECK(!pr_protocol_parse_line(NULL, &m));
    CHECK(!pr_protocol_parse_line("$PR,STAT,1,2,3,4", NULL));

    /* overlong line / overlong fields */
    char big[400];
    memset(big, 'A', sizeof(big));
    memcpy(big, "$PR,BLE,", 8);
    big[399] = 0;
    CHECK(!pr_protocol_parse_line(big, &m));
    /* long name is truncated, still valid */
    char body[400];
    char name[100];
    memset(name, 'n', 99);
    name[99] = 0;
    snprintf(body, sizeof(body), "$PR,BLE,00:25:DF:12:34:56,-61,P,-,-,%s", name);
    CHECK(parse(body, &m));
    CHECK(strlen(m.name) == PR_NAME_MAX - 1);
    name[60] = 0;
    snprintf(body, sizeof(body), "$PR,HELLO,%s,%s,%s", name, name, name);
    CHECK(parse(body, &m));
    CHECK(strlen(m.fw_version) == 11 && strlen(m.chip) == 11 && strlen(m.caps) == 7);
    snprintf(body, sizeof(body), "$PR,RID,5A:01:02:03:04:05,-80,B,%s,-,-,-,-,-", name);
    CHECK(parse(body, &m));
    CHECK(strlen(m.rid.uas_id) == 20);
}

static void test_assembler(void) {
    PrLineAssembler a;
    const char* out = NULL;
    pr_line_assembler_reset(&a);
    const char* s = "$PR,STAT,1,2,3,4\r\n\r\n\n$PR,STAT,5,6,7,8\n";
    int lines = 0;
    PrMessage m;
    for(const char* p = s; *p; p++) {
        if(pr_line_assembler_feed(&a, *p, &out)) {
            lines++;
            CHECK(strchr(out, '\r') == NULL);
            CHECK(pr_protocol_parse_line(out, &m));
            CHECK(m.uptime_s == (lines == 1 ? 1u : 5u));
        }
    }
    CHECK(lines == 2);

    /* 300-char line is dropped, next good line OK */
    char big[310];
    memset(big, 'x', 300);
    big[0] = '$';
    big[300] = '\n';
    big[301] = 0;
    lines = 0;
    for(const char* p = big; *p; p++) lines += pr_line_assembler_feed(&a, *p, &out) ? 1 : 0;
    CHECK(lines == 0);
    for(const char* p = "$PR,STAT,9,9,9,9\n"; *p; p++) lines += pr_line_assembler_feed(&a, *p, &out) ? 1 : 0;
    CHECK(lines == 1 && pr_protocol_parse_line(out, &m) && m.uptime_s == 9);

    /* exactly PR_LINE_MAX is accepted, +1 is dropped */
    char edge[PR_LINE_MAX + 3];
    memset(edge, 'y', sizeof(edge));
    edge[PR_LINE_MAX] = '\n';
    lines = 0;
    for(size_t i = 0; i <= PR_LINE_MAX; i++) lines += pr_line_assembler_feed(&a, edge[i], &out) ? 1 : 0;
    CHECK(lines == 1 && strlen(out) == PR_LINE_MAX);
    lines = 0;
    for(size_t i = 0; i < PR_LINE_MAX + 1; i++) pr_line_assembler_feed(&a, 'y', &out);
    lines += pr_line_assembler_feed(&a, '\n', &out) ? 1 : 0;
    CHECK(lines == 0);
    CHECK(!pr_line_assembler_feed(NULL, 'a', &out));
}

/* ---------------- signatures ---------------- */

static void test_sig_parse(void) {
    PrSignature s;
    CHECK(pr_sigdb_parse_line("BODYCAM|HIGH|OUI|00:25:DF|Axon bodycam/Taser", &s));
    CHECK(s.category == PrCatBodycam && s.confidence == PrConfHigh && s.type == PrSigOui && s.value == 0x0025DF);
    CHECK_STR(s.label, "Axon bodycam/Taser");
    CHECK(pr_sigdb_parse_line("  glasses | med | cid | 0x01ab | Meta  ", &s));
    CHECK(s.category == PrCatGlasses && s.value == 0x01AB && s.confidence == PrConfMed);
    CHECK_STR(s.label, "Meta");
    CHECK(pr_sigdb_parse_line("GLASSES|MED|SVC|fd5f|x", &s) && s.value == 0xFD5F && s.type == PrSigSvc);
    CHECK(pr_sigdb_parse_line("HIDDENCAM|LOW|SSID|IpCam|\"ipcam\" SSID", &s));
    CHECK_STR(s.pattern, "ipcam");
    CHECK_STR(s.label, "\"ipcam\" SSID");
    CHECK(pr_sigdb_parse_line("ALPR|HIGH|NAME|FS Ext Battery|Flock battery", &s));
    CHECK_STR(s.pattern, "fs ext battery");
    CHECK(pr_sigdb_parse_line("DRONE|HIGH|IEOUI|26:37:12|DJI", &s) && s.type == PrSigIeOui && s.value == 0x263712);
    CHECK(pr_sigdb_parse_line("ALPR|HIGH|MAC|aa:bb:cc:dd:ee:ff|X", &s) && s.type == PrSigMac && s.mac[5] == 0xFF);
    CHECK(pr_sigdb_parse_line("DRONE|HIGH|OUI|26:37:12|aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", &s));
    CHECK(strlen(s.label) == PR_LABEL_MAX - 1);

    CHECK(!pr_sigdb_parse_line("", &s));
    CHECK(!pr_sigdb_parse_line("   ", &s));
    CHECK(!pr_sigdb_parse_line("# comment", &s));
    CHECK(!pr_sigdb_parse_line("  # comment", &s));
    CHECK(!pr_sigdb_parse_line(NULL, &s));
    CHECK(!pr_sigdb_parse_line("DRONE|HIGH|SSID|  |label", &s));
    CHECK(!pr_sigdb_parse_line("DRONE|HIGH|SSID|abc|", &s));
    CHECK(!pr_sigdb_parse_line("DRONE|HIGH|SSID|abc", &s));
    CHECK(!pr_sigdb_parse_line("NOPE|HIGH|SSID|abc|x", &s));
    CHECK(!pr_sigdb_parse_line("DRONE|NONE|SSID|abc|x", &s));
    CHECK(!pr_sigdb_parse_line("DRONE|HIGH|XXX|abc|x", &s));
    CHECK(!pr_sigdb_parse_line("DRONE|HIGH|OUI|00:25|x", &s));
    CHECK(!pr_sigdb_parse_line("DRONE|HIGH|OUI|00:25:GG|x", &s));
    CHECK(!pr_sigdb_parse_line("DRONE|HIGH|CID|12345|x", &s));
    CHECK(!pr_sigdb_parse_line("DRONE|HIGH|CID|0x|x", &s));
    CHECK(!pr_sigdb_parse_line("DRONE|HIGH|MAC|aa:bb:cc|x", &s));
    CHECK(!pr_sigdb_parse_line("DRONE|HIGH|SSID|aaaaaaaaaaaaaaaaaaaaaaaaaaaaaa|x", &s));
    char longline[400];
    memset(longline, 'a', sizeof(longline));
    longline[399] = 0;
    CHECK(!pr_sigdb_parse_line(longline, &s));
}

static void test_sig_helpers(void) {
    CHECK_STR(pr_category_token(PrCatBodycam), "BODYCAM");
    CHECK_STR(pr_category_token(PrCatGlasses), "GLASSES");
    CHECK_STR(pr_category_token(PrCatVehicle), "VEHICLE");
    CHECK_STR(pr_category_token(PrCatDrone), "DRONE");
    CHECK_STR(pr_category_token(PrCatHiddenCam), "HIDDENCAM");
    CHECK_STR(pr_category_token(PrCatAlpr), "ALPR");
    CHECK_STR(pr_category_name(PrCatBodycam), "Body camera");
    CHECK_STR(pr_category_name(PrCatGlasses), "Smart glasses");
    CHECK_STR(pr_category_name(PrCatVehicle), "MDT / vehicle");
    CHECK_STR(pr_category_name(PrCatDrone), "Drone");
    CHECK_STR(pr_category_name(PrCatHiddenCam), "Hidden/IP camera");
    CHECK_STR(pr_category_name(PrCatAlpr), "ALPR / fixed cam");
    for(int c = 0; c < PrCatCount; c++) CHECK(strlen(pr_category_short((PrCategory)c)) == 4);
    CHECK_STR(pr_category_short(PrCatVehicle), "MDT ");
    CHECK_STR(pr_category_short(PrCatNone), "----");
    CHECK_STR(pr_confidence_token(PrConfLow), "LOW");
    CHECK_STR(pr_confidence_token(PrConfMed), "MED");
    CHECK_STR(pr_confidence_token(PrConfHigh), "HIGH");
    CHECK_STR(pr_confidence_token(PrConfNone), "NONE");
    CHECK_STR(pr_sigtype_token(PrSigIeOui), "IEOUI");
    CHECK_STR(pr_category_token((PrCategory)99), "NONE");
}

typedef struct {
    size_t lines, sigs;
    size_t cats[PrCatCount];
} DefaultsAcc;

static void defaults_line(const char* l, void* ctx) {
    DefaultsAcc* acc = ctx;
    PrSignature s, s2;
    char buf[200];
    const char* t = l;
    acc->lines++;
    while(*t == ' ') t++;
    if(*t == '#' || *t == '\0') {
        CHECK(!pr_sigdb_parse_line(l, &s));
        return;
    }
    if(!pr_sigdb_parse_line(l, &s)) {
        printf("  default line fails to parse: %s\n", l);
        CHECK(false);
        return;
    }
    acc->sigs++;
    acc->cats[s.category]++;
    CHECK(strlen(s.label) <= 23);
    if(s.type == PrSigOui || s.type == PrSigIeOui) CHECK(!(((s.value >> 16) & 0x02) && s.type == PrSigOui));
    size_t n = pr_sigdb_format_line(&s, buf, sizeof(buf));
    CHECK(n == strlen(buf) && n > 0);
    CHECK(pr_sigdb_parse_line(buf, &s2));
    CHECK(memcmp(&s, &s2, sizeof(s)) == 0 || (s.type == s2.type && s.value == s2.value &&
          s.category == s2.category && s.confidence == s2.confidence &&
          strcmp(s.label, s2.label) == 0 && strcmp(s.pattern, s2.pattern) == 0 &&
          memcmp(s.mac, s2.mac, 6) == 0));
    /* round trip is textually stable */
    char buf2[200];
    pr_sigdb_format_line(&s2, buf2, sizeof(buf2));
    CHECK_STR(buf, buf2);
}

static void test_defaults(void) {
    DefaultsAcc acc;
    size_t sigs, *cats;
    memset(&acc, 0, sizeof(acc));
    CHECK(sigfile_each_line(SIGFILE_DEFAULT, defaults_line, &acc));
    sigs = acc.sigs;
    cats = acc.cats;
    CHECK(acc.lines > 100);
    printf("  default signatures: %zu (", (size_t)sigs);
    for(int c = 1; c < PrCatCount; c++) printf("%s=%zu ", pr_category_token((PrCategory)c), (size_t)cats[c]);
    printf(")\n");
    CHECK(sigs < 500 && sigs > 300);
    for(int c = 1; c < PrCatCount; c++) CHECK(cats[c] > 0);

    load_db();
    CHECK(g_db.count == sigs);
    CHECK(pr_sigdb_count(&g_db, PrCatNone) == sigs);
    CHECK(pr_sigdb_count(&g_db, PrCatDrone) == cats[PrCatDrone]);
    CHECK(pr_sigdb_count(NULL, PrCatNone) == 0);

    /* every stored entry expands back to a signature that formats and re-parses identically */
    for(size_t i = 0; i < g_db.count; i++) {
        PrSignature a, b;
        char fa[200], fb[200];
        CHECK(pr_sigdb_get(&g_db, i, &a));
        CHECK(pr_sigdb_format_line(&a, fa, sizeof(fa)) > 0);
        CHECK(pr_sigdb_parse_line(fa, &b));
        pr_sigdb_format_line(&b, fb, sizeof(fb));
        CHECK_STR(fa, fb);
    }

    /* capacity: items full -> add fails, db unchanged */
    {
        PrSignature s;
        SMALLDB(sd, 3, 512);
        for(size_t i = 0; i < 3; i++) {
            CHECK(pr_sigdb_get(&g_db, i, &s));
            CHECK(pr_sigdb_add(&sd, &s));
        }
        CHECK(sd.count == 3);
        CHECK(!pr_sigdb_add(&sd, &s));
        CHECK(sd.count == 3);
    }
    {
        PrSignature s;
        char tiny[5];
        CHECK(pr_sigdb_get(&g_db, 0, &s));
        CHECK(pr_sigdb_format_line(&s, tiny, sizeof(tiny)) == 0);
    }

    /* the shipped table must be much smaller than the old 64-byte-per-slot layout */
    {
        size_t heap = sizeof(PrSigEntry) * g_db.count + g_db.pool_used;
        printf(
            "  sig heap for defaults: %zu entries x %zu + pool %zu = %zu bytes (old layout: %zu)\n",
            g_db.count, sizeof(PrSigEntry), g_db.pool_used, heap, sizeof(PrSignature) * 512);
        CHECK(heap < 12000);
    }
}

static void test_sizes(void) {
    CHECK(sizeof(PrSigEntry) == 12);
    CHECK(PR_SIG_NO_DATA == 0xFFFFu);
}

static PrSignature mksig(const char* line) {
    PrSignature s;
    memset(&s, 0, sizeof(s));
    if(!pr_sigdb_parse_line(line, &s)) {
        printf("  mksig: bad line %s\n", line);
        CHECK(false);
    }
    return s;
}

static void test_intern(void) {
    /* identical labels / patterns are stored once */
    SMALLDB(d, 16, 512);
    char naive[64];
    size_t naive_total = 0;
    const char* lines[] = {
        "ALPR|HIGH|SSID|flock|Flock-like SSID",
        "ALPR|HIGH|SSID|flck|Flock-like SSID",
        "ALPR|HIGH|SSID|penguin|Flock-like SSID",
        "ALPR|HIGH|NAME|flock|Flock name",
        "ALPR|HIGH|TAG|flock|Flock name",
        "ALPR|HIGH|OUI|3C:61:05|Flock-like SSID",
        "ALPR|MED|MAC|aa:bb:cc:dd:ee:ff|same",
        "ALPR|MED|MAC|aa:bb:cc:dd:ee:ff|same",
        "ALPR|MED|NAME|same|same", /* label == pattern */
    };
    (void)naive;
    for(size_t i = 0; i < sizeof(lines) / sizeof(lines[0]); i++) {
        PrSignature s = mksig(lines[i]);
        naive_total += pr_sig_pool_bytes(&s);
        CHECK(pr_sigdb_add(&d, &s));
    }
    /* "Flock-like SSID\0"=16 "flock\0"=6 "flck\0"=5 "penguin\0"=8 "Flock name\0"=11
     * "same\0"=5 (also shared by the NAME pattern) + two MACs 12 */
    CHECK(d.pool_used == 16 + 6 + 5 + 8 + 11 + 5 + 12);
    CHECK(d.pool_used < naive_total);
    CHECK(d.items[0].label_off == d.items[1].label_off);
    CHECK(d.items[0].label_off == d.items[2].label_off);
    CHECK(d.items[0].label_off == d.items[5].label_off);
    CHECK(d.items[0].data_off == d.items[3].data_off); /* "flock" pattern shared */
    CHECK(d.items[3].data_off == d.items[4].data_off); /* TAG and NAME alike */
    CHECK(d.items[5].data_off == PR_SIG_NO_DATA);
    CHECK(d.items[6].data_off != d.items[7].data_off); /* MAC bytes are not deduped */
    CHECK(d.items[8].label_off == d.items[8].data_off);
    CHECK(d.items[6].label_off == d.items[8].label_off);

    /* the real default file: pool far below the naive sum */
    {
        SigFileStats st;
        PrSignatureDb db;
        CHECK(sigfile_load(&db, SIGFILE_DEFAULT, &st) == st.sigs);
        printf("  pool: %zu bytes interned vs %zu naive\n", db.pool_used, st.pool);
        CHECK(db.pool_used * 2 < st.pool);
        CHECK(db.pool_used <= st.pool);
        sigfile_free(&db);
    }
}

static void test_get_roundtrip(void) {
    const char* lines[] = {
        "BODYCAM|HIGH|OUI|00:25:DF|Axon bodycam/Taser",
        "ALPR|HIGH|MAC|aa:bb:cc:00:ff:01|Exact MAC",
        "GLASSES|HIGH|CID|0x0D53|Luxottica",
        "GLASSES|MED|SVC|FD5F|Meta service",
        "BODYCAM|MED|NAME|AxOn|Axon name",
        "HIDDENCAM|LOW|SSID|IpCam|ipcam ssid",
        "DRONE|HIGH|IEOUI|26:37:12|DJI",
        "GLASSES|MED|TAG|Marauder-Meta|Meta (Marauder)",
        "ALPR|HIGH|MAC|00:00:00:00:00:00|zero mac", /* embedded NULs in raw bytes */
    };
    const size_t n = sizeof(lines) / sizeof(lines[0]);
    SMALLDB(d, 16, 400);
    PrSignature in[16];
    for(size_t i = 0; i < n; i++) {
        in[i] = mksig(lines[i]);
        CHECK(pr_sigdb_add(&d, &in[i]));
    }
    for(size_t i = 0; i < n; i++) {
        PrSignature out;
        char a[200], b[200];
        memset(&out, 0xAA, sizeof(out));
        CHECK(pr_sigdb_get(&d, i, &out));
        CHECK(out.type == in[i].type && out.category == in[i].category);
        CHECK(out.confidence == in[i].confidence && out.value == in[i].value);
        CHECK(memcmp(out.mac, in[i].mac, PR_MAC_LEN) == 0);
        CHECK_STR(out.pattern, in[i].pattern);
        CHECK_STR(out.label, in[i].label);
        CHECK(pr_sigdb_format_line(&in[i], a, sizeof(a)) > 0);
        CHECK(pr_sigdb_format_line(&out, b, sizeof(b)) > 0);
        CHECK_STR(a, b);
        CHECK(pr_sig_required_caps(&out) == pr_sig_required_caps(&in[i]));
    }
    {
        PrSignature out;
        CHECK(!pr_sigdb_get(&d, n, &out));
        CHECK(!pr_sigdb_get(NULL, 0, &out));
        CHECK(!pr_sigdb_get(&d, 0, NULL));
    }
    /* a MAC entry with a second MAC also matches by raw bytes */
    {
        PrMessage m;
        PrMatch mt;
        memset(&m, 0, sizeof(m));
        m.type = PrMsgSta;
        pr_protocol_parse_mac("aa:bb:cc:00:ff:01", m.mac);
        m.mac[0] = 0xA8; /* keep the test about MAC, not OUI */
        CHECK(!pr_sigdb_match(&d, &m, &mt));
        pr_protocol_parse_mac("aa:bb:cc:00:ff:01", m.mac);
        CHECK(pr_sigdb_match(&d, &m, &mt));
        CHECK(mt.sig_index == 1);
        CHECK_STR(mt.label, "Exact MAC");
    }
}

static void test_add_failures(void) {
    PrSignature s;
    /* items full: unchanged */
    {
        SMALLDB(d, 2, 256);
        s = mksig("ALPR|HIGH|SSID|a|one");
        CHECK(pr_sigdb_add(&d, &s));
        s = mksig("ALPR|HIGH|SSID|b|two");
        CHECK(pr_sigdb_add(&d, &s));
        size_t used = d.pool_used;
        char snap[256];
        memcpy(snap, d.pool, sizeof(snap));
        PrSigEntry e0 = d.items[0], e1 = d.items[1];
        s = mksig("ALPR|HIGH|SSID|c|three");
        CHECK(!pr_sigdb_add(&d, &s));
        CHECK(d.count == 2 && d.pool_used == used);
        CHECK(memcmp(&e0, &d.items[0], sizeof(e0)) == 0 && memcmp(&e1, &d.items[1], sizeof(e1)) == 0);
        CHECK(memcmp(snap, d.pool, used) == 0);
    }
    /* pool full: unchanged, even when label fit but pattern did not */
    {
        SMALLDB(d, 8, 12);
        s = mksig("ALPR|HIGH|SSID|abc|label"); /* 6 + 4 = 10 bytes */
        CHECK(pr_sigdb_add(&d, &s));
        CHECK(d.pool_used == 10);
        s = mksig("ALPR|HIGH|SSID|zz|x"); /* label 2 fits, pattern 3 does not (12 total) */
        CHECK(pr_sig_pool_bytes(&s) == 2 + 3);
        CHECK(!pr_sigdb_add(&d, &s));
        CHECK(d.count == 1 && d.pool_used == 10);
        s = mksig("ALPR|HIGH|MAC|aa:bb:cc:dd:ee:ff|m"); /* 2 + 6 */
        CHECK(!pr_sigdb_add(&d, &s));
        CHECK(d.count == 1 && d.pool_used == 10);
        /* a sig made only of existing strings still fits */
        s = mksig("ALPR|LOW|SSID|abc|label");
        CHECK(pr_sig_pool_bytes(&s) == 10);
        CHECK(pr_sigdb_add(&d, &s));
        CHECK(d.count == 2 && d.pool_used == 10);
        /* and an OUI with an existing label needs no pool at all */
        s = mksig("ALPR|LOW|OUI|01:02:04|label");
        CHECK(pr_sigdb_add(&d, &s) && d.pool_used == 10);
    }
    /* guard rails */
    {
        SMALLDB(d, 2, 32);
        s = mksig("ALPR|HIGH|SSID|a|one");
        CHECK(!pr_sigdb_add(NULL, &s));
        CHECK(!pr_sigdb_add(&d, NULL));
        pr_sigdb_init(&d, NULL, 0, NULL, 0);
        CHECK(!pr_sigdb_add(&d, &s));
    }
    /* sizing pass is an upper bound of the real usage */
    {
        SMALLDB(d, 4, 64);
        const char* l[] = {"ALPR|HIGH|NAME|x|x", "ALPR|HIGH|MAC|01:02:03:04:05:06|lbl", "ALPR|HIGH|CID|0x1|c"};
        size_t need = 0;
        for(int i = 0; i < 3; i++) {
            s = mksig(l[i]);
            need += pr_sig_pool_bytes(&s);
            CHECK(pr_sigdb_add(&d, &s));
        }
        CHECK(d.pool_used <= need);
        CHECK(pr_sig_pool_bytes(NULL) == 0);
    }
}

static void test_offset_limit(void) {
    /* offsets are uint16: with a pool larger than 64 KiB the db must refuse, not wrap */
    size_t cap = 70000;
    char* pool = malloc(cap);
    PrSigEntry* items = malloc(sizeof(PrSigEntry) * 4000);
    PrSignatureDb d;
    char lab[PR_LABEL_MAX];
    size_t added = 0;
    pr_sigdb_init(&d, items, 4000, pool, cap);
    for(size_t i = 0; i < 4000; i++) {
        PrSignature s;
        memset(&s, 0, sizeof(s));
        s.type = PrSigOui;
        s.category = PrCatAlpr;
        s.confidence = PrConfHigh;
        s.value = (uint32_t)i;
        snprintf(lab, sizeof(lab), "unique label %04u", (unsigned)(i % 10000)); /* 17 chars + NUL = 18 bytes */
        memcpy(s.label, lab, strlen(lab) + 1);
        if(!pr_sigdb_add(&d, &s)) break;
        added++;
    }
    CHECK(added > 3000 && added < 4000); /* ~65535 / 20 */
    CHECK(d.count == added);
    CHECK(d.pool_used <= 0xFFFFu + 18);
    for(size_t i = 0; i < d.count; i++) {
        PrSignature o;
        CHECK(d.items[i].label_off <= 0xFFFEu);
        CHECK(pr_sigdb_get(&d, i, &o));
        snprintf(lab, sizeof(lab), "unique label %04u", (unsigned)(i % 10000));
        CHECK_STR(o.label, lab);
        CHECK(o.value == (uint32_t)i);
    }
    /* the refused add left the db usable and unchanged */
    {
        size_t used = d.pool_used, cnt = d.count;
        PrSignature s;
        memset(&s, 0, sizeof(s));
        s.type = PrSigOui;
        s.category = PrCatAlpr;
        s.confidence = PrConfHigh;
        strcpy(s.label, "another new label");
        CHECK(!pr_sigdb_add(&d, &s));
        CHECK(d.count == cnt && d.pool_used == used);
        /* but an existing label can still be reused (no new offset needed) */
        strcpy(s.label, "unique label 0000");
        CHECK(pr_sigdb_add(&d, &s));
        CHECK(d.pool_used == used && d.items[d.count - 1].label_off == d.items[0].label_off);
    }
    free(items);
    free(pool);
}

static void test_matching(void) {
    PrMatch mt;
    PrMessage m;
    load_db();

    /* Axon OUI */
    m = ble("00:25:DF:12:34:56", -60, false);
    CHECK(pr_sigdb_match(&g_db, &m, &mt));
    CHECK(mt.category == PrCatBodycam && mt.confidence == PrConfHigh && mt.sig_index >= 0 && (size_t)mt.sig_index < g_db.count);
    CHECK_STR(mt.reason, "OUI 00:25:DF");
    CHECK_STR(mt.label, "Axon bodycam/Taser");
    /* same with random flag: no OUI match */
    m = ble("00:25:DF:12:34:56", -60, true);
    CHECK(!pr_sigdb_match(&g_db, &m, &mt));
    CHECK(mt.category == PrCatNone && mt.confidence == PrConfNone);
    /* LAA bssid skip: 62:60:1F has 0x02 bit and DJI OUI 60:60:1F would be "62:.." */
    memset(&m, 0, sizeof(m));
    m.type = PrMsgWap;
    pr_protocol_parse_mac("60:60:1F:AA:BB:CC", m.mac);
    CHECK(pr_sigdb_match(&g_db, &m, &mt) && mt.category == PrCatDrone && mt.confidence == PrConfMed);
    CHECK_STR(mt.reason, "OUI 60:60:1F");
    m.mac[0] = 0x62; /* locally administered */
    CHECK(!pr_sigdb_match(&g_db, &m, &mt));
    /* synthetic db: LAA OUI sig must still never match */
    {
        SMALLDB(d, 2, 64);
        PrSignature s;
        CHECK(pr_sigdb_parse_line("ALPR|HIGH|OUI|82:6B:F2|laa", &s));
        pr_sigdb_add(&d, &s);
        memset(&m, 0, sizeof(m));
        m.type = PrMsgSta;
        pr_protocol_parse_mac("82:6B:F2:00:00:01", m.mac);
        CHECK(!pr_sigdb_match(&d, &m, &mt));
        /* MAC rule still matches */
        CHECK(pr_sigdb_parse_line("ALPR|HIGH|MAC|82:6B:F2:00:00:01|exact", &s));
        pr_sigdb_add(&d, &s);
        CHECK(pr_sigdb_match(&d, &m, &mt));
        CHECK_STR(mt.reason, "MAC 82:6B:F2:00:00:01");
    }

    /* Glasses precedence */
    m = ble("6A:11:22:33:44:55", -70, true);
    m.has_cid = true;
    m.cid = 0x0D53;
    m.uuid_count = 1;
    m.uuids[0] = 0xFD5F;
    CHECK(pr_sigdb_match(&g_db, &m, &mt));
    CHECK(mt.category == PrCatGlasses && mt.confidence == PrConfHigh);
    CHECK_STR(mt.reason, "BLE company ID 0x0D53");
    m.cid = 0x01AB;
    CHECK(pr_sigdb_match(&g_db, &m, &mt));
    CHECK(mt.confidence == PrConfMed);
    CHECK_STR(mt.reason, "BLE company ID 0x01AB"); /* tie: first in db order (CID before SVC) */
    m.has_cid = false;
    CHECK(pr_sigdb_match(&g_db, &m, &mt));
    CHECK(mt.confidence == PrConfMed);
    CHECK_STR(mt.reason, "BLE service 0xFD5F");
    /* BLE service FFFA -> drone */
    m = ble("6A:11:22:33:44:55", -70, true);
    m.uuid_count = 2;
    m.uuids[0] = 0x1234;
    m.uuids[1] = 0xFFFA;
    CHECK(pr_sigdb_match(&g_db, &m, &mt) && mt.category == PrCatDrone && mt.confidence == PrConfHigh);
    /* BLE name, case-insensitive */
    m = ble("6A:11:22:33:44:55", -70, true);
    strcpy(m.name, "AXON Body 3 XYZ");
    CHECK(pr_sigdb_match(&g_db, &m, &mt));
    CHECK(mt.category == PrCatBodycam && mt.confidence == PrConfMed);
    CHECK_STR(mt.reason, "Name has 'axon'");
    /* name with only partial pattern should not match */
    strcpy(m.name, "ax");
    CHECK(!pr_sigdb_match(&g_db, &m, &mt));

    /* SSID case-insensitive */
    memset(&m, 0, sizeof(m));
    m.type = PrMsgWap;
    pr_protocol_parse_mac("02:11:22:33:44:55", m.mac);
    strcpy(m.name, "My-IPCAM-42");
    CHECK(pr_sigdb_match(&g_db, &m, &mt));
    CHECK(mt.category == PrCatHiddenCam && mt.confidence == PrConfMed);
    CHECK_STR(mt.reason, "SSID has 'ipcam'");
    strcpy(m.name, "TELLO-ABC123");
    CHECK(pr_sigdb_match(&g_db, &m, &mt) && mt.category == PrCatDrone);
    /* SSID rules don't apply to BLE names / STA */
    m = ble("6A:11:22:33:44:55", -70, true);
    strcpy(m.name, "ipcam");
    CHECK(!pr_sigdb_match(&g_db, &m, &mt));

    /* IEOUI 26:37:12 */
    memset(&m, 0, sizeof(m));
    m.type = PrMsgWap;
    pr_protocol_parse_mac("12:34:56:78:9A:BC", m.mac);
    m.ieoui_count = 2;
    m.ieouis[0] = 0x00FFEE;
    m.ieouis[1] = 0x263712;
    CHECK(pr_sigdb_match(&g_db, &m, &mt));
    CHECK(mt.category == PrCatDrone && mt.confidence == PrConfHigh);
    CHECK_STR(mt.reason, "Beacon IE 26:37:12");
    m.ieouis[1] = 0xFA0BBC;
    CHECK(pr_sigdb_match(&g_db, &m, &mt) && mt.category == PrCatDrone);
    CHECK_STR(mt.reason, "Beacon IE FA:0B:BC");

    /* RID */
    memset(&m, 0, sizeof(m));
    m.type = PrMsgRid;
    m.transport = 'B';
    pr_protocol_parse_mac("5A:01:02:03:04:05", m.mac);
    CHECK(pr_sigdb_match(&g_db, &m, &mt));
    CHECK(mt.category == PrCatDrone && mt.confidence == PrConfHigh && mt.sig_index == -1);
    CHECK_STR(mt.reason, "Remote ID (BLE)");
    CHECK_STR(mt.label, "Remote ID drone");
    m.transport = 'W';
    pr_sigdb_match(&g_db, &m, &mt);
    CHECK_STR(mt.reason, "Remote ID (WiFi)");
    m.transport = 'N';
    pr_sigdb_match(&g_db, &m, &mt);
    CHECK_STR(mt.reason, "Remote ID (NAN)");
    CHECK(pr_sigdb_match(NULL, &m, &mt)); /* RID needs no db */

    /* STA with Hikvision OUI */
    {
        char mac[18];
        const char* hik = NULL;
        for(size_t i = 0; i < g_db.count; i++)
            if(strcmp(g_db.pool + g_db.items[i].label_off, "Hikvision IP camera") == 0) {
                snprintf(
                    mac, sizeof(mac), "%02X:%02X:%02X:00:00:01", (unsigned)((g_db.items[i].value >> 16) & 0xFF),
                    (unsigned)((g_db.items[i].value >> 8) & 0xFF), (unsigned)(g_db.items[i].value & 0xFF));
                hik = mac;
                break;
            }
        CHECK(hik != NULL);
        memset(&m, 0, sizeof(m));
        m.type = PrMsgSta;
        pr_protocol_parse_mac(hik, m.mac);
        CHECK(pr_sigdb_match(&g_db, &m, &mt));
        CHECK(mt.category == PrCatHiddenCam && mt.confidence == PrConfMed);
        CHECK(strncmp(mt.reason, "OUI ", 4) == 0);
    }
    /* non-matching, non-message types */
    m = ble("10:20:30:40:50:60", -50, false);
    CHECK(!pr_sigdb_match(&g_db, &m, &mt));
    m.type = PrMsgStat;
    CHECK(!pr_sigdb_match(&g_db, &m, &mt));
    CHECK(!pr_sigdb_match(&g_db, NULL, &mt));
    CHECK(!pr_sigdb_match(NULL, &m, &mt));

    /* tie -> first in db order; higher conf later wins */
    {
        SMALLDB(d, 3, 128);
        PrSignature s;
        pr_sigdb_parse_line("ALPR|MED|NAME|foo|first", &s);
        pr_sigdb_add(&d, &s);
        pr_sigdb_parse_line("DRONE|MED|NAME|foo|second", &s);
        pr_sigdb_add(&d, &s);
        pr_sigdb_parse_line("GLASSES|HIGH|NAME|oo|third", &s);
        m = ble("10:20:30:40:50:60", -50, false);
        strcpy(m.name, "FOO");
        CHECK(pr_sigdb_match(&d, &m, &mt) && mt.category == PrCatAlpr);
        pr_sigdb_add(&d, &s);
        CHECK(pr_sigdb_match(&d, &m, &mt) && mt.category == PrCatGlasses);
    }
}

/* ---------------- tracker ---------------- */

static PrMessage rid_msg(const char* mac, int rssi, const char* id, bool loc, int32_t lat, bool op) {
    PrMessage m;
    memset(&m, 0, sizeof(m));
    m.type = PrMsgRid;
    m.transport = 'B';
    pr_protocol_parse_mac(mac, m.mac);
    m.rssi = (int8_t)rssi;
    if(id) strcpy(m.rid.uas_id, id);
    if(loc) {
        m.rid.has_location = true;
        m.rid.lat_e7 = lat;
        m.rid.lon_e7 = -lat;
        m.rid.alt_m = 50;
    }
    if(op) {
        m.rid.has_operator = true;
        m.rid.op_lat_e7 = 7;
        m.rid.op_lon_e7 = 8;
    }
    return m;
}

static void test_tracker_basic(void) {
    static PrTracker t;
    PrDevice* d = NULL;
    PrMessage m;
    load_db();
    pr_tracker_init(&t);
    CHECK(t.filter.min_rssi == -100 && t.filter.min_confidence == PrConfLow && t.filter.expiry_ms == 120000);
    for(int c = 1; c < PrCatCount; c++) CHECK((t.filter.category_mask >> c) & 1);

    m = ble("00:25:DF:12:34:56", -70, false);
    CHECK(pr_tracker_ingest(&t, &g_db, &m, 1000, &d) == PrUpdateNew);
    CHECK(d && d->used && d->hits == 1 && d->rssi_last == -70 && d->rssi_max == -70);
    CHECK(d->first_seen_ms == 1000 && d->last_seen_ms == 1000 && d->source == PrSrcBle);
    CHECK(d->category == PrCatBodycam && d->confidence == PrConfHigh);
    CHECK_STR(d->reason, "OUI 00:25:DF");
    CHECK(!d->alerted);

    m.rssi = -50;
    CHECK(pr_tracker_ingest(&t, &g_db, &m, 2000, &d) == PrUpdateExisting);
    CHECK(d->hits == 2 && d->rssi_last == -50 && d->rssi_max == -50 && d->last_seen_ms == 2000 && d->first_seen_ms == 1000);
    m.rssi = -80;
    CHECK(pr_tracker_ingest(&t, &g_db, &m, 3000, &d) == PrUpdateExisting);
    CHECK(d->rssi_last == -80 && d->rssi_max == -50);
    CHECK(pr_tracker_count(&t, PrCatNone) == 1 && pr_tracker_count(&t, PrCatBodycam) == 1);
    CHECK(pr_tracker_count(&t, PrCatDrone) == 0);
    CHECK(t.msgs_total == 3 && t.msgs_matched == 3);
    d->alerted = true;

    /* non-matching / non-ingestible */
    m = ble("10:20:30:40:50:60", -50, false);
    CHECK(pr_tracker_ingest(&t, &g_db, &m, 3000, &d) == PrUpdateNone && d == NULL);
    CHECK(t.msgs_total == 4 && t.msgs_matched == 3);
    memset(&m, 0, sizeof(m));
    m.type = PrMsgStat;
    CHECK(pr_tracker_ingest(&t, &g_db, &m, 3000, &d) == PrUpdateNone);
    CHECK(t.msgs_total == 4);

    /* upgrade: BLE name (MED, axon) then Axon OUI? use random addr first so OUI skipped */
    m = ble("00:25:DF:99:99:99", -60, true);
    strcpy(m.name, "Axon Body");
    CHECK(pr_tracker_ingest(&t, &g_db, &m, 4000, &d) == PrUpdateNew);
    CHECK(d->confidence == PrConfMed);
    m.addr_random = false;
    CHECK(pr_tracker_ingest(&t, &g_db, &m, 5000, &d) == PrUpdateUpgraded);
    CHECK(d->confidence == PrConfHigh && d->hits == 2);
    CHECK_STR(d->reason, "OUI 00:25:DF");
    CHECK_STR(d->name, "Axon Body");
    m.name[0] = 0;
    CHECK(pr_tracker_ingest(&t, &g_db, &m, 6000, &d) == PrUpdateExisting);
    CHECK_STR(d->name, "Axon Body"); /* empty name does not erase */
    CHECK(pr_tracker_count(&t, PrCatNone) == 2);

    /* WAP vs STA vs BLE with same MAC are distinct */
    memset(&m, 0, sizeof(m));
    m.type = PrMsgWap;
    pr_protocol_parse_mac("00:25:DF:12:34:56", m.mac);
    m.rssi = -40;
    m.channel = 6;
    strcpy(m.name, "x");
    CHECK(pr_tracker_ingest(&t, &g_db, &m, 7000, &d) == PrUpdateNew);
    CHECK(d->source == PrSrcWifiAp && d->channel == 6);
    m.type = PrMsgSta;
    CHECK(pr_tracker_ingest(&t, &g_db, &m, 7000, &d) == PrUpdateNew);
    CHECK(d->source == PrSrcWifiSta);
    CHECK(pr_tracker_count(&t, PrCatNone) == 4);
    m.channel = 11;
    CHECK(pr_tracker_ingest(&t, &g_db, &m, 8000, &d) == PrUpdateExisting && d->channel == 11);

    /* clear keeps filter */
    t.filter.min_rssi = -77;
    pr_tracker_clear(&t);
    CHECK(pr_tracker_count(&t, PrCatNone) == 0 && t.msgs_total == 0 && t.filter.min_rssi == -77);
}

static void test_tracker_filters(void) {
    static PrTracker t;
    PrMessage m;
    PrDevice* d;
    load_db();
    pr_tracker_init(&t);
    t.filter.min_rssi = -75;
    m = ble("00:25:DF:12:34:56", -76, false);
    CHECK(pr_tracker_ingest(&t, &g_db, &m, 1, &d) == PrUpdateNone);
    CHECK(t.msgs_total == 1 && t.msgs_matched == 0);
    m.rssi = -75;
    CHECK(pr_tracker_ingest(&t, &g_db, &m, 1, &d) == PrUpdateNew);

    pr_tracker_init(&t);
    t.filter.category_mask = (uint8_t)(1u << PrCatDrone);
    CHECK(pr_tracker_ingest(&t, &g_db, &m, 1, &d) == PrUpdateNone);
    PrMessage r = rid_msg("5A:01:02:03:04:05", -80, "X", false, 0, false);
    CHECK(pr_tracker_ingest(&t, &g_db, &r, 1, &d) == PrUpdateNew);

    pr_tracker_init(&t);
    t.filter.min_confidence = PrConfHigh;
    m = ble("6A:11:22:33:44:55", -50, true);
    strcpy(m.name, "axon"); /* MED */
    CHECK(pr_tracker_ingest(&t, &g_db, &m, 1, &d) == PrUpdateNone);
    t.filter.min_confidence = PrConfMed;
    CHECK(pr_tracker_ingest(&t, &g_db, &m, 1, &d) == PrUpdateNew);
}

static void test_tracker_evict_expire_sort(void) {
    static PrTracker t;
    PrMessage m;
    PrDevice* d;
    load_db();
    pr_tracker_init(&t);
    t.filter.expiry_ms = 1000;
    /* fill with MED devices (Meta CID, random addr) */
    for(int i = 0; i < PR_MAX_DEVICES; i++) {
        char mac[18];
        snprintf(mac, sizeof(mac), "6A:00:00:00:00:%02X", i);
        m = ble(mac, -60, true);
        m.has_cid = true;
        m.cid = 0x01AB;
        CHECK(pr_tracker_ingest(&t, &g_db, &m, (uint32_t)(100 + i * 10), &d) == PrUpdateNew);
    }
    CHECK(pr_tracker_count(&t, PrCatNone) == PR_MAX_DEVICES);
    /* LOW newcomer can't evict MED */
    m = ble("6A:AA:00:00:00:01", -60, true);
    strcpy(m.name, "bodyworn");
    CHECK(pr_tracker_ingest(&t, &g_db, &m, 5000, &d) == PrUpdateNone && d == NULL);
    CHECK(pr_tracker_count(&t, PrCatNone) == PR_MAX_DEVICES);
    /* MED newcomer evicts the oldest (index 0) */
    m = ble("6A:BB:00:00:00:01", -60, true);
    m.has_cid = true;
    m.cid = 0x01AB;
    CHECK(pr_tracker_ingest(&t, &g_db, &m, 5000, &d) == PrUpdateNew && d != NULL);
    CHECK(pr_tracker_count(&t, PrCatNone) == PR_MAX_DEVICES);
    {
        uint8_t first[6];
        pr_protocol_parse_mac("6A:00:00:00:00:00", first);
        int found = 0;
        for(int i = 0; i < PR_MAX_DEVICES; i++)
            if(t.devices[i].used && memcmp(t.devices[i].mac, first, 6) == 0) found = 1;
        CHECK(!found);
    }
    /* HIGH newcomer also evicts */
    m = ble("00:25:DF:00:00:01", -60, false);
    CHECK(pr_tracker_ingest(&t, &g_db, &m, 5001, &d) == PrUpdateNew);
    CHECK(pr_tracker_count(&t, PrCatNone) == PR_MAX_DEVICES);

    /* expiry: everything seen <=5001 */
    CHECK(pr_tracker_expire(&t, 5500) == PR_MAX_DEVICES - 2); /* only the 5000/5001 ones survive */
    CHECK(pr_tracker_count(&t, PrCatNone) == 2);
    CHECK(pr_tracker_expire(&t, 6000) == 0); /* ages 1000/999: not yet older than expiry */
    CHECK(pr_tracker_expire(&t, 6001) == 1); /* 5000 is now 1001 old */
    CHECK(pr_tracker_count(&t, PrCatNone) == 1);
    CHECK(pr_tracker_expire(&t, 6002) == 1);
    CHECK(pr_tracker_count(&t, PrCatNone) == 0);
    CHECK(pr_tracker_top(&t) == NULL);

    /* sorting */
    pr_tracker_init(&t);
    PrMessage a = ble("00:25:DF:00:00:01", -70, false); /* HIGH -70 */
    PrMessage b = ble("00:25:DF:00:00:02", -50, false); /* HIGH -50 */
    PrMessage c = ble("6A:00:00:00:00:03", -30, true); /* MED -30 */
    c.has_cid = true;
    c.cid = 0x01AB;
    PrMessage e = ble("6A:00:00:00:00:04", -20, true); /* LOW -20 */
    strcpy(e.name, "bodyworn");
    pr_tracker_ingest(&t, &g_db, &e, 1, &d);
    pr_tracker_ingest(&t, &g_db, &a, 1, &d);
    pr_tracker_ingest(&t, &g_db, &c, 1, &d);
    pr_tracker_ingest(&t, &g_db, &b, 1, &d);
    const PrDevice* arr[PR_MAX_DEVICES];
    size_t n = pr_tracker_sorted(&t, arr, PR_MAX_DEVICES);
    CHECK(n == 4);
    CHECK(arr[0]->rssi_last == -50 && arr[1]->rssi_last == -70 && arr[2]->rssi_last == -30 && arr[3]->rssi_last == -20);
    CHECK(pr_tracker_top(&t) == arr[0]);
    CHECK(pr_tracker_sorted(&t, arr, 2) == 2 && arr[0]->rssi_last == -50);
    CHECK(pr_tracker_sorted(&t, arr, 0) == 0);
}

static void test_tracker_rid(void) {
    static PrTracker t;
    PrDevice* d;
    load_db();
    pr_tracker_init(&t);
    PrMessage m = rid_msg("5A:01:02:03:04:05", -80, "ID123", true, 407128000, true);
    CHECK(pr_tracker_ingest(&t, &g_db, &m, 1000, &d) == PrUpdateNew);
    CHECK(d->has_rid && d->rid.has_location && d->rid.has_operator && d->source == PrSrcRemoteId);
    CHECK_STR(d->name, "ID123");
    CHECK(d->category == PrCatDrone && d->confidence == PrConfHigh);
    CHECK_STR(d->reason, "Remote ID (BLE)");

    /* update without location/operator/id keeps old; */
    m = rid_msg("5A:01:02:03:04:05", -70, NULL, false, 0, false);
    CHECK(pr_tracker_ingest(&t, &g_db, &m, 2000, &d) == PrUpdateExisting);
    CHECK(d->rid.has_location && d->rid.lat_e7 == 407128000 && d->rid.lon_e7 == -407128000 && d->rid.alt_m == 50);
    CHECK(d->rid.has_operator && d->rid.op_lat_e7 == 7);
    CHECK_STR(d->rid.uas_id, "ID123");
    /* new location replaces */
    m = rid_msg("5A:01:02:03:04:05", -70, NULL, true, 500, false);
    pr_tracker_ingest(&t, &g_db, &m, 3000, &d);
    CHECK(d->rid.lat_e7 == 500 && d->rid.has_operator && d->hits == 3);

    /* RID without id: name stays empty; later id fills name */
    m = rid_msg("5A:01:02:03:04:06", -70, NULL, false, 0, false);
    CHECK(pr_tracker_ingest(&t, &g_db, &m, 3000, &d) == PrUpdateNew);
    CHECK(d->name[0] == 0 && d->has_rid);
    m = rid_msg("5A:01:02:03:04:06", -70, "NEWID", false, 0, false);
    pr_tracker_ingest(&t, &g_db, &m, 3100, &d);
    CHECK_STR(d->name, "NEWID");

    /* BLE then RID from same MAC share one device; BLE->RID upgrade */
    PrMessage b = ble("5A:AA:02:03:04:05", -60, true);
    strcpy(b.name, "ray-ban meta"); /* MED glasses */
    CHECK(pr_tracker_ingest(&t, &g_db, &b, 4000, &d) == PrUpdateNew);
    m = rid_msg("5A:AA:02:03:04:05", -60, "Q", false, 0, false);
    CHECK(pr_tracker_ingest(&t, &g_db, &m, 4100, &d) == PrUpdateUpgraded);
    CHECK(d->category == PrCatDrone && d->hits == 2 && d->has_rid);
    CHECK_STR(d->name, "ray-ban meta");
    CHECK(pr_tracker_count(&t, PrCatNone) == 3);
}

/* ---------------- fuzz ---------------- */

static uint32_t g_rng = 0x1234567u;
static uint32_t rnd(void) {
    g_rng ^= g_rng << 13;
    g_rng ^= g_rng >> 17;
    g_rng ^= g_rng << 5;
    return g_rng;
}

static void test_fuzz(void) {
    static const char* seeds[] = {
        "$PR,HELLO,1.0.0,ESP32-S3,WB",
        "$PR,BLE,00:25:DF:12:34:56,-61,P,-,-,-",
        "$PR,BLE,6A:11:22:33:44:55,-70,R,0D53,FD5F;FFFA,Name",
        "$PR,WAP,60:60:1F:AA:BB:CC,-55,6,TELLO-ABC123,263712;FA0BBC",
        "$PR,STA,AA:BB:CC:00:11:22,-48,1,B8:A4:4F:01:02:03",
        "$PR,RID,5A:01:02:03:04:05,-80,B,1581F5FKD229400000,407128000,-740060000,120,407120000,-740050000",
        "$PR,STAT,120,3456,7890,2",
        "BODYCAM|HIGH|OUI|00:25:DF|Axon bodycam/Taser",
    };
    static const char alphabet[] = "$PR,*-:;|0123456789ABCDEFabcdef xyz\r\n\t";
    static PrTracker t;
    PrLineAssembler a;
    PrMessage m;
    PrSignature s;
    char line[400];
    char stream[600];
    int parsed = 0;
    load_db();
    pr_tracker_init(&t);
    pr_line_assembler_reset(&a);
    for(int iter = 0; iter < 20000; iter++) {
        const char* seed = seeds[rnd() % (sizeof(seeds) / sizeof(seeds[0]))];
        size_t n = strlen(seed);
        memcpy(line, seed, n + 1);
        uint32_t muts = rnd() % 6;
        for(uint32_t k = 0; k < muts; k++) {
            uint32_t op = rnd() % 5;
            size_t pos = n ? rnd() % n : 0;
            if(op == 0 && n) line[pos] = (char)(rnd() & 0xFF);
            else if(op == 1 && n) line[pos] = alphabet[rnd() % (sizeof(alphabet) - 1)];
            else if(op == 2 && n) {
                memmove(line + pos, line + pos + 1, n - pos);
                n--;
            } else if(op == 3 && n + 2 < 300) {
                memmove(line + pos + 1, line + pos, n - pos + 1);
                line[pos] = alphabet[rnd() % (sizeof(alphabet) - 1)];
                n++;
            } else if(op == 4) {
                n = n ? rnd() % (n + 1) : 0;
                line[n] = 0;
            }
        }
        if(iter % 50 == 0) { /* long junk */
            n = 250 + rnd() % 100;
            for(size_t i = 0; i < n; i++) line[i] = alphabet[rnd() % (sizeof(alphabet) - 1)];
            if(iter % 100 == 0) memcpy(line, "$PR,", 4);
            line[n] = 0;
        }
        /* strip embedded NULs/newlines issues: strings are NUL-terminated anyway */
        line[n] = 0;
        if(pr_protocol_parse_line(line, &m)) {
            parsed++;
            pr_tracker_ingest(&t, &g_db, &m, (uint32_t)iter, NULL);
        }
        (void)pr_sigdb_parse_line(line, &s);
        /* sealed mutated line sometimes */
        if(n < 300 && line[0] == '$') {
            snprintf(stream, sizeof(stream), "%s", line);
            if(pr_protocol_seal_line(stream, sizeof(stream))) {
                if(iter % 3 == 0) pr_protocol_parse_line(stream, &m);
            }
        }
        /* feed as byte stream, incl. raw random bytes */
        size_t sl = 0;
        for(size_t i = 0; i < n && sl < sizeof(stream) - 2; i++) stream[sl++] = line[i];
        stream[sl++] = '\n';
        for(size_t i = 0; i < sl; i++) {
            const char* out;
            if(pr_line_assembler_feed(&a, stream[i], &out)) {
                if(pr_protocol_parse_line(out, &m)) parsed++;
            }
        }
        for(int i = 0; i < 20; i++) {
            const char* out;
            pr_line_assembler_feed(&a, (char)rnd(), &out);
        }
        if(iter % 1000 == 0) pr_tracker_expire(&t, (uint32_t)iter + 200000);
    }
    printf("  fuzz: %d parsed lines survived\n", parsed);
    CHECK(parsed > 0);
}

int main(void) {
    RUN(test_checksum_seal_command);
    RUN(test_mac);
    RUN(test_examples);
    RUN(test_checksum_forms);
    RUN(test_malformed);
    RUN(test_assembler);
    RUN(test_sig_parse);
    RUN(test_sig_helpers);
    RUN(test_sizes);
    RUN(test_defaults);
    RUN(test_intern);
    RUN(test_get_roundtrip);
    RUN(test_add_failures);
    RUN(test_offset_limit);
    RUN(test_matching);
    RUN(test_tracker_basic);
    RUN(test_tracker_filters);
    RUN(test_tracker_evict_expire_sort);
    RUN(test_tracker_rid);
    RUN(test_fuzz);
    sigfile_free(&g_db);
    printf("\n%d tests, %d checks, %d failures\n", g_tests, g_checks, g_fail);
    return g_fail ? 1 : 0;
}
