/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 T. Corven
 */
/* Host unit tests for the Marauder backend (core/pr_marauder.c, tag signatures,
 * rssi_unknown tracker semantics). Build/run: make test */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pr_marauder.h"
#include "pr_protocol.h"
#include "pr_signatures.h"
#include "sigfile.h"
#include "pr_tracker.h"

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
        printf("%s\n", #f); \
        f(); \
        if(g_fail != before) printf("  ^^^ %s FAILED\n", #f); \
    } while(0)

static PrSignatureDb g_db;

static bool mac_is(const uint8_t* m, const char* txt) {
    uint8_t e[PR_MAC_LEN];
    return pr_protocol_parse_mac(txt, e) && memcmp(m, e, PR_MAC_LEN) == 0;
}

static PrMrdLineResult P(PrMarauderParser* p, const char* line, PrMessage* m) {
    return pr_marauder_parse_line(p, line, PrMrdStepNone, m);
}

/* ---------------- parser: info ---------------- */

static void test_info(void) {
    PrMarauderParser p;
    PrMessage m;
    pr_marauder_parser_init(&p);
    CHECK(!p.info.seen_banner);
    CHECK(P(&p, "Firmware: Marauder", &m) == PrMrdLineInfo);
    CHECK(p.info.seen_banner);
    CHECK(p.info.version == 0);
    CHECK(P(&p, "Version: v1.14.3", &m) == PrMrdLineInfo);
    CHECK(p.info.version == 11403);
    CHECK_STR(p.info.version_str, "v1.14.3");
    CHECK(P(&p, " Hardware: Flipper Zero WiFi Dev Board  ", &m) == PrMrdLineInfo);
    CHECK(strncmp(p.info.hardware, "Flipper Zero WiFi Dev", 21) == 0);
    CHECK(strlen(p.info.hardware) == 23); /* truncated to 24-1 */
    CHECK(!p.info.bt_unsupported);
    CHECK(P(&p, "Bluetooth not supported", &m) == PrMrdLineInfo);
    CHECK(p.info.bt_unsupported);

    pr_marauder_parser_init(&p);
    CHECK(P(&p, "Version: v1.21.0", &m) == PrMrdLineInfo);
    CHECK(p.info.seen_banner && p.info.version == 12100);
    CHECK(P(&p, "Version: garbage", &m) == PrMrdLineNone);
    CHECK(p.info.version == 12100);

    CHECK(pr_marauder_parse_version("v1.18.0") == 11800);
    CHECK(pr_marauder_parse_version("1.18") == 11800);
    CHECK(pr_marauder_parse_version("v1.14.3-dev") == 11403);
    CHECK(pr_marauder_parse_version("V0.9.12") == 912);
    CHECK(pr_marauder_parse_version("v1") == 0);
    CHECK(pr_marauder_parse_version("") == 0);
    CHECK(pr_marauder_parse_version("vx.y") == 0);
    CHECK(pr_marauder_parse_version(NULL) == 0);
    CHECK(pr_marauder_parse_version("v1.100.0") == 0);
    CHECK(pr_marauder_parse_version("v1.2.") == 10200);
}

/* ---------------- parser: chatter ---------------- */

static void test_chatter(void) {
    static const char* const junk[] = {
        "",
        "   ",
        "Starting Bluetooth scan...",
        "Stopping WiFi tran/recv",
        "Scanning for APs and Stations. Stop with stopscan",
        "> sniffbt",
        "  > scanall",
        "# comment",
        "stopscan",
        "info",
        "-67",
        "-67 ",
        "-67 Device:",
        "-67 Device: ",
        "-67 foo",
        "-67 Ch: 6",
        "0 Device: aa:bb:cc:dd:ee:ff",
        "5 Device: aa:bb:cc:dd:ee:ff",
        "-128 Device: aa:bb:cc:dd:ee:ff",
        "-0 Device: aa:bb:cc:dd:ee:ff",
        "-12345 Device: foo",
        "Meta Device: 0 foo",
        "Meta Device: -60",
        "Meta Device:-60 foo",
        "-62 Ch: 0 60:60:1f:aa:bb:cc ESSID: x",
        "-62 Ch: 197 60:60:1f:aa:bb:cc ESSID: x",
        "-62 Ch: 6 60:60:1f:aa:bb ESSID: x",
        "-62 Ch: 6 60:60:1f:aa:bb:cg ESSID: x",
        "-62 Ch: 6 60-60-1f-aa-bb-cc ESSID: x",
        "3: sta: 2c:aa:8e:11:22:33 -> sta: aa:bb:cc:dd:ee:ff",
        "3: ap: 2c:aa:8e:11:22:33 -> ap: aa:bb:cc:dd:ee:ff",
        "3: sta: 2c:aa:8e:11:22 -> ap: aa:bb:cc:dd:ee:ff",
        "RID,1,2,3",
        "RID",
        "Name: foo",
        "Serial: foo",
        "Firmware: other",
        "WiFi scan started",
    };
    PrMarauderParser p;
    PrMessage m;
    pr_marauder_parser_init(&p);
    for(size_t i = 0; i < sizeof(junk) / sizeof(junk[0]); i++) {
        PrMrdLineResult r = P(&p, junk[i], &m);
        if(r != PrMrdLineNone) printf("  not None: \"%s\"\n", junk[i]);
        CHECK(r == PrMrdLineNone);
    }
    CHECK(P(NULL, "x", &m) == PrMrdLineNone);
    CHECK(P(&p, NULL, &m) == PrMrdLineNone);
    CHECK(pr_marauder_parse_line(&p, "x", PrMrdStepNone, NULL) == PrMrdLineNone);
}

/* ---------------- parser: BLE ---------------- */

static void test_ble(void) {
    PrMarauderParser p;
    PrMessage m, m2;
    uint8_t pm[PR_MAC_LEN];
    pr_marauder_parser_init(&p);

    CHECK(P(&p, "-67 Device: 00:25:df:12:34:56", &m) == PrMrdLineMessage);
    CHECK(m.type == PrMsgBle && m.rssi == -67 && !m.rssi_unknown && !m.addr_random);
    CHECK(mac_is(m.mac, "00:25:df:12:34:56"));
    CHECK_STR(m.name, "");
    CHECK_STR(m.tag, "");

    CHECK(P(&p, "-71 Device: Axon Body 3 X60A1234", &m) == PrMrdLineMessage);
    CHECK(m.type == PrMsgBle && m.rssi == -71);
    CHECK_STR(m.name, "Axon Body 3 X60A1234");
    pr_marauder_pseudo_mac("Axon Body 3 X60A1234", pm);
    CHECK(memcmp(m.mac, pm, PR_MAC_LEN) == 0);
    CHECK_STR(m.tag, "");

    /* uppercase MAC, leading/trailing whitespace variants, prompt prefix */
    CHECK(P(&p, " -67 Device: 00:25:DF:12:34:56  ", &m) == PrMrdLineMessage);
    CHECK(mac_is(m.mac, "00:25:df:12:34:56"));
    CHECK(P(&p, "\t-67 Device: 00:25:DF:12:34:56\r", &m) == PrMrdLineMessage);
    CHECK(P(&p, "-67   Device:    Foo", &m) == PrMrdLineMessage);
    CHECK_STR(m.name, "Foo");
    CHECK(P(&p, "> -67 Device: Foo", &m) == PrMrdLineNone);

    /* name that is *almost* a MAC -> treated as name */
    CHECK(P(&p, "-67 Device: 00:25:df:12:34:5", &m) == PrMrdLineMessage);
    CHECK_STR(m.name, "00:25:df:12:34:5");
    CHECK(P(&p, "-67 Device: 00:25:df:12:34:56:78", &m) == PrMrdLineMessage);
    CHECK_STR(m.name, "00:25:df:12:34:56:78");

    /* control chars -> '_' , truncation to 32 chars */
    CHECK(P(&p, "-67 Device: A\x01" "B\x1f" "C", &m) == PrMrdLineMessage);
    CHECK_STR(m.name, "A_B_C");
    CHECK(P(&p, "-67 Device: 0123456789012345678901234567890123456789", &m) == PrMrdLineMessage);
    CHECK_STR(m.name, "01234567890123456789012345678901");
    CHECK(strlen(m.name) == 32);

    /* RSSI bounds */
    CHECK(P(&p, "-127 Device: Foo", &m) == PrMrdLineMessage && m.rssi == -127);
    CHECK(P(&p, "-1 Device: Foo", &m) == PrMrdLineMessage && m.rssi == -1);

    /* META */
    CHECK(P(&p, "Meta Device: -60  Ray-Ban Meta 0A1B", &m) == PrMrdLineMessage);
    CHECK(m.type == PrMsgBle && m.rssi == -60);
    CHECK_STR(m.name, "Ray-Ban Meta 0A1B");
    CHECK_STR(m.tag, "marauder-meta");
    pr_marauder_pseudo_mac("Ray-Ban Meta 0A1B", pm);
    CHECK(memcmp(m.mac, pm, PR_MAC_LEN) == 0);
    CHECK(P(&p, "Meta Device: -60  c8:11:22:33:44:55", &m2) == PrMrdLineMessage);
    CHECK(mac_is(m2.mac, "c8:11:22:33:44:55"));
    CHECK_STR(m2.name, "");
    CHECK_STR(m2.tag, "marauder-meta");
    CHECK(P(&p, " Meta Device: -61 Foo bar ", &m) == PrMrdLineMessage);
    CHECK_STR(m.name, "Foo bar");
    CHECK(m.rssi == -61);
}

/* ---------------- parser: Flock ---------------- */

static void test_flock(void) {
    PrMarauderParser p;
    PrMessage m;
    pr_marauder_parser_init(&p);

    CHECK(P(&p, "-58 70:C9:4E:11:22:33", &m) == PrMrdLineMessage);
    CHECK(m.type == PrMsgBle && m.rssi == -58);
    CHECK(mac_is(m.mac, "70:c9:4e:11:22:33"));
    CHECK_STR(m.tag, "marauder-flock");
    CHECK_STR(m.name, "");
    CHECK(p.flock_pending);

    CHECK(P(&p, " Name: Penguin-1234", &m) == PrMrdLineMessage);
    CHECK(m.type == PrMsgBle && m.rssi == -58);
    CHECK(mac_is(m.mac, "70:c9:4e:11:22:33"));
    CHECK_STR(m.name, "Penguin-1234");
    CHECK_STR(m.tag, "marauder-flock");

    /* serial ignored when a name was given */
    CHECK(P(&p, " Serial: TN72023022000771", &m) == PrMrdLineNone);
    CHECK(!p.flock_pending);
    /* stray Name/Serial without a pending flock are ignored */
    CHECK(P(&p, " Name: Foo", &m) == PrMrdLineNone);

    /* name empty -> serial becomes the name */
    CHECK(P(&p, "-59 70:C9:4E:11:22:34", &m) == PrMrdLineMessage);
    CHECK(P(&p, " Name: ", &m) == PrMrdLineNone);
    CHECK(P(&p, " Serial: TN7202", &m) == PrMrdLineMessage);
    CHECK_STR(m.name, "TN7202");
    CHECK(mac_is(m.mac, "70:c9:4e:11:22:34"));
    CHECK(m.rssi == -59);

    /* N/A serial and name */
    CHECK(P(&p, "-59 70:C9:4E:11:22:35", &m) == PrMrdLineMessage);
    CHECK(P(&p, " Name: N/A", &m) == PrMrdLineNone);
    CHECK(P(&p, " Serial: N/A", &m) == PrMrdLineNone);

    /* an interrupting line cancels pending state but is itself processed (nothing lost) */
    CHECK(P(&p, "-59 70:C9:4E:11:22:36", &m) == PrMrdLineMessage);
    CHECK(P(&p, "-71 Device: Axon Body 3", &m) == PrMrdLineMessage);
    CHECK_STR(m.name, "Axon Body 3");
    CHECK(P(&p, " Serial: X", &m) == PrMrdLineNone);

    /* back-to-back flock hits */
    CHECK(P(&p, "-50 70:C9:4E:00:00:01", &m) == PrMrdLineMessage);
    CHECK(P(&p, "-51 70:C9:4E:00:00:02", &m) == PrMrdLineMessage);
    CHECK(mac_is(m.mac, "70:c9:4e:00:00:02") && m.rssi == -51);

    /* trailing / leading space variants of name */
    CHECK(P(&p, "-50 70:C9:4E:00:00:01  ", &m) == PrMrdLineMessage);
    CHECK(P(&p, "  Name:   Penguin-9  ", &m) == PrMrdLineMessage);
    CHECK_STR(m.name, "Penguin-9");
}

/* ---------------- parser: Wi-Fi ---------------- */

static void test_wifi(void) {
    PrMarauderParser p;
    PrMessage m;
    pr_marauder_parser_init(&p);

    CHECK(P(&p, "-62 Ch: 6 60:60:1f:aa:bb:cc ESSID: TELLO-ABC123 64 00 ", &m) == PrMrdLineMessage);
    CHECK(m.type == PrMsgWap && m.rssi == -62 && m.channel == 6 && !m.rssi_unknown);
    CHECK(mac_is(m.mac, "60:60:1f:aa:bb:cc") && mac_is(m.bssid, "60:60:1f:aa:bb:cc"));
    CHECK_STR(m.name, "TELLO-ABC123");
    CHECK_STR(m.tag, "");

    /* hidden: ESSID equals BSSID (double space as in the fixture) */
    CHECK(P(&p, "-80 Ch: 11 d4:13:f8:01:02:03 ESSID:  d4:13:f8:01:02:03 64 00 ", &m) == PrMrdLineMessage);
    CHECK(m.channel == 11 && m.rssi == -80);
    CHECK(mac_is(m.mac, "d4:13:f8:01:02:03"));
    CHECK_STR(m.name, "");
    CHECK(P(&p, "-80 Ch: 11 d4:13:f8:01:02:03 ESSID: D4:13:F8:01:02:03", &m) == PrMrdLineMessage);
    CHECK_STR(m.name, "");

    /* no interval suffix (sniffbeacon style) */
    CHECK(P(&p, "-62 Ch: 6 60:60:1f:aa:bb:cc ESSID: TELLO-ABC123", &m) == PrMrdLineMessage);
    CHECK_STR(m.name, "TELLO-ABC123");
    /* leading space and trailing spaces */
    CHECK(P(&p, " -62 Ch: 6 60:60:1f:aa:bb:cc ESSID: TELLO-ABC123   ", &m) == PrMrdLineMessage);
    CHECK_STR(m.name, "TELLO-ABC123");

    /* empty SSID, with and without interval */
    CHECK(P(&p, "-62 Ch: 6 60:60:1f:aa:bb:cc ESSID: ", &m) == PrMrdLineMessage);
    CHECK_STR(m.name, "");
    CHECK(P(&p, "-62 Ch: 6 60:60:1f:aa:bb:cc ESSID:", &m) == PrMrdLineMessage);
    CHECK_STR(m.name, "");
    CHECK(P(&p, "-62 Ch: 6 60:60:1f:aa:bb:cc ESSID: 64 00", &m) == PrMrdLineMessage);
    CHECK_STR(m.name, "");

    /* SSID containing " ESSID: " is kept intact */
    CHECK(P(&p, "-62 Ch: 1 60:60:1f:aa:bb:cc ESSID: my ESSID: home 64 00", &m) == PrMrdLineMessage);
    CHECK_STR(m.name, "my ESSID: home");

    /* Documented limitation: a real SSID ending in two hex tokens loses them. */
    CHECK(P(&p, "-62 Ch: 1 60:60:1f:aa:bb:cc ESSID: Cafe 64 00 64 00", &m) == PrMrdLineMessage);
    CHECK_STR(m.name, "Cafe 64 00");
    CHECK(P(&p, "-62 Ch: 1 60:60:1f:aa:bb:cc ESSID: Room 12 AB", &m) == PrMrdLineMessage);
    CHECK_STR(m.name, "Room");
    /* but a single token / non-hex is kept */
    CHECK(P(&p, "-62 Ch: 1 60:60:1f:aa:bb:cc ESSID: Room 12", &m) == PrMrdLineMessage);
    CHECK_STR(m.name, "Room 12");
    CHECK(P(&p, "-62 Ch: 1 60:60:1f:aa:bb:cc ESSID: Room 12 AG", &m) == PrMrdLineMessage);
    CHECK_STR(m.name, "Room 12 AG");

    /* control chars + truncation */
    CHECK(P(&p, "-62 Ch: 1 60:60:1f:aa:bb:cc ESSID: A\x07" "B", &m) == PrMrdLineMessage);
    CHECK_STR(m.name, "A_B");
    CHECK(P(&p, "-62 Ch: 196 60:60:1f:aa:bb:cc ESSID: 0123456789012345678901234567890123456789", &m) == PrMrdLineMessage);
    CHECK(m.channel == 196);
    CHECK(strlen(m.name) == 32);
    CHECK(P(&p, "-62 Ch: 1 60:60:1f:aa:bb:cc ESSID: x", &m) == PrMrdLineMessage && m.channel == 1);

    /* STA */
    CHECK(P(&p, "3: sta: 2c:aa:8e:11:22:33 -> ap: aa:bb:cc:dd:ee:ff", &m) == PrMrdLineMessage);
    CHECK(m.type == PrMsgSta && m.rssi_unknown && m.rssi == 0);
    CHECK(mac_is(m.mac, "2c:aa:8e:11:22:33"));
    CHECK(mac_is(m.bssid, "aa:bb:cc:dd:ee:ff"));
    CHECK(P(&p, "4: ap: aa:bb:cc:dd:ee:ff -> sta: 9c:8e:cd:44:55:66", &m) == PrMrdLineMessage);
    CHECK(m.type == PrMsgSta && m.rssi_unknown);
    CHECK(mac_is(m.mac, "9c:8e:cd:44:55:66"));
    CHECK(mac_is(m.bssid, "aa:bb:cc:dd:ee:ff"));
    CHECK(P(&p, "  4: ap: AA:BB:CC:DD:EE:FF -> sta: 9C:8E:CD:44:55:66  ", &m) == PrMrdLineMessage);
    CHECK(mac_is(m.mac, "9c:8e:cd:44:55:66"));
}

/* ---------------- parser: Remote ID ---------------- */

#define RID_FIXTURE \
    "RID,123456,1581F5FKD229400000,FA-OP-123,4,0,-72,15,2.0,active,0,0,0,0,40.7128000,-74.0060000,120.5,1,30.0,1,5.0,1,90,1,40.7120000,-74.0050000,0,0,0,0,0"

static void test_rid(void) {
    PrMarauderParser p;
    PrMessage m;
    uint8_t pm[PR_MAC_LEN];
    pr_marauder_parser_init(&p);

    CHECK(P(&p, RID_FIXTURE, &m) == PrMrdLineMessage);
    CHECK(m.type == PrMsgRid && m.rssi == -72 && !m.rssi_unknown);
    CHECK(m.transport == 'B');
    CHECK_STR(m.rid.uas_id, "1581F5FKD229400000");
    pr_marauder_pseudo_mac("1581F5FKD229400000", pm);
    CHECK(memcmp(m.mac, pm, PR_MAC_LEN) == 0);
    CHECK(m.rid.has_location && m.rid.lat_e7 == 407128000 && m.rid.lon_e7 == -740060000);
    CHECK(m.rid.alt_m == 120);
    CHECK(m.rid.has_operator && m.rid.op_lat_e7 == 407120000 && m.rid.op_lon_e7 == -740050000);
    CHECK_STR(m.tag, "");

    /* leading / trailing spaces */
    CHECK(P(&p, "  " RID_FIXTURE "  ", &m) == PrMrdLineMessage);
    CHECK(m.rid.lat_e7 == 407128000);

    /* lost -> ignored */
    CHECK(P(&p, "RID,1,AB,OP,4,0,-72,15,2.0,lost,0,0,0,0,40.7128000,-74.0060000,120.5,1,30.0,1,5.0,1,90,1,40.7120000,-74.0050000,0,0,0,0,0,0", &m) == PrMrdLineNone);

    /* transports */
    CHECK(P(&p, "RID,1,AB,OP,1,6,-72,15,2.0,active,0,0,0,0,1,2,3,1,0,0,0,0,0,0,0,0,0", &m) == PrMrdLineMessage);
    CHECK(m.transport == 'W' && m.channel == 6);
    CHECK(P(&p, "RID,1,AB,OP,2,6,-72,15,2.0,active,0,0,0,0,1,2,3,1,0,0,0,0,0,0,0,0,0", &m) == PrMrdLineMessage);
    CHECK(m.transport == 'N');
    CHECK(P(&p, "RID,1,AB,OP,8,0,-72,15,2.0,active,0,0,0,0,1,2,3,1,0,0,0,0,0,0,0,0,0", &m) == PrMrdLineMessage);
    CHECK(m.transport == 'B');
    CHECK(m.rid.has_location && m.rid.lat_e7 == 10000000 && m.rid.lon_e7 == 20000000);
    CHECK(m.rid.alt_m == 3);
    CHECK(!m.rid.has_operator); /* 0/0 */

    /* decimal parsing variants */
    CHECK(P(&p, "RID,1,AB,OP,4,0,-72,15,2.0,active,0,0,0,0,40.71,-74.0060000999,-5.9,1,0,0,0,0,0,0,0,0,0", &m) == PrMrdLineMessage);
    CHECK(m.rid.lat_e7 == 407100000 && m.rid.lon_e7 == -740060000 && m.rid.alt_m == -5);
    CHECK(P(&p, "RID,1,AB,OP,4,0,-72,15,2.0,active,0,0,0,0,-0.5,179,120.9,0,0,0,0,0,0,0,0,0,0", &m) == PrMrdLineMessage);
    CHECK(m.rid.lat_e7 == -5000000 && m.rid.lon_e7 == 1790000000);
    CHECK(m.rid.alt_m == 0); /* altvalid 0 */
    CHECK(P(&p, "RID,1,AB,OP,4,0,-72,15,2.0,active,0,0,0,0,90,-180,99999999,1,0,0,0,0,0,0,0,0,0", &m) == PrMrdLineMessage);
    CHECK(m.rid.has_location && m.rid.lat_e7 == 900000000 && m.rid.lon_e7 == -1800000000);
    CHECK(m.rid.alt_m == 32767);

    /* out of range / bad coords -> message without location */
    CHECK(P(&p, "RID,1,AB,OP,4,0,-72,15,2.0,active,0,0,0,0,90.0000001,10,1,1,0,0,0,0,0,0,0,0,0", &m) == PrMrdLineMessage);
    CHECK(!m.rid.has_location);
    CHECK(P(&p, "RID,1,AB,OP,4,0,-72,15,2.0,active,0,0,0,0,10,180.1,1,1,0,0,0,0,0,0,0,0,0", &m) == PrMrdLineMessage);
    CHECK(!m.rid.has_location);
    CHECK(P(&p, "RID,1,AB,OP,4,0,-72,15,2.0,active,0,0,0,0,abc,10,1,1,0,0,0,0,0,0,0,0,0", &m) == PrMrdLineMessage);
    CHECK(!m.rid.has_location);
    CHECK(P(&p, "RID,1,AB,OP,4,0,-72,15,2.0,active,0,0,0,0,0,0,1,1,0,0,0,0,0,0,0,0,0", &m) == PrMrdLineMessage);
    CHECK(!m.rid.has_location);
    CHECK(P(&p, "RID,1,AB,OP,4,0,-72,15,2.0,active,0,0,0,0,,,,,,,,,,,,,0", &m) == PrMrdLineMessage);
    CHECK(!m.rid.has_location && !m.rid.has_operator);
    CHECK(P(&p, "RID,1,AB,OP,4,0,-72,15,2.0,active,0,0,0,0,1,2,3,1,0,0,0,0,0,0,91,0,0", &m) == PrMrdLineMessage);
    CHECK(!m.rid.has_operator);

    /* MAC as source id */
    CHECK(P(&p, "RID,1,AA:bb:cc:dd:ee:ff,OP,4,0,-72,15,2.0,active,0,0,0,0,1,2,3,1,0,0,0,0,0,0,0,0,0", &m) == PrMrdLineMessage);
    CHECK(mac_is(m.mac, "aa:bb:cc:dd:ee:ff"));
    CHECK_STR(m.rid.uas_id, "AA:bb:cc:dd:ee:ff");

    /* long id is truncated to 20 chars */
    CHECK(P(&p, "RID,1,0123456789012345678901234,OP,4,0,-72,15,2.0,active,0,0,0,0,1,2,3,1,0,0,0,0,0,0,0,0,0", &m) == PrMrdLineMessage);
    CHECK(strlen(m.rid.uas_id) == 20);

    /* rejects: rssi 0 / positive / out of range, too few fields, empty id */
    CHECK(P(&p, "RID,1,AB,OP,4,0,0,15,2.0,active,0,0,0,0,1,2,3,1,0,0,0,0,0,0,0,0,0", &m) == PrMrdLineNone);
    CHECK(P(&p, "RID,1,AB,OP,4,0,-200,15,2.0,active,0,0,0,0,1,2,3,1,0,0,0,0,0,0,0,0,0", &m) == PrMrdLineNone);
    CHECK(P(&p, "RID,1,AB,OP,4,0,-72,15,2.0,active,0,0,0,0,1,2,3,1,0,0,0,0,0,0,0,0", &m) == PrMrdLineNone);
    CHECK(P(&p, "RID,1,,OP,4,0,-72,15,2.0,active,0,0,0,0,1,2,3,1,0,0,0,0,0,0,0,0,0", &m) == PrMrdLineNone);
    CHECK(P(&p, "RIDX,1,AB,OP,4,0,-72,15,2.0,active,0,0,0,0,1,2,3,1,0,0,0,0,0,0,0,0,0", &m) == PrMrdLineNone);
}

/* ---------------- pseudo MAC ---------------- */

static void test_pseudo_mac(void) {
    uint8_t a[PR_MAC_LEN], b[PR_MAC_LEN], c[PR_MAC_LEN];
    pr_marauder_pseudo_mac("Axon Body 3", a);
    pr_marauder_pseudo_mac("Axon Body 3", b);
    pr_marauder_pseudo_mac("Axon Body 4", c);
    CHECK(memcmp(a, b, PR_MAC_LEN) == 0);
    CHECK(memcmp(a, c, PR_MAC_LEN) != 0);
    CHECK((a[0] & 0x02) != 0); /* locally administered */
    CHECK((a[0] & 0x01) == 0); /* unicast */
    pr_marauder_pseudo_mac("", a);
    CHECK((a[0] & 0x03) == 0x02);
    pr_marauder_pseudo_mac(NULL, a);
    CHECK((a[0] & 0x03) == 0x02);

    /* never matches an OUI rule: names equal to a vendor string / many random names */
    {
        char name[24];
        PrMessage m;
        PrMatch mt;
        memset(&m, 0, sizeof(m));
        m.type = PrMsgBle;
        for(int i = 0; i < 3000; i++) {
            snprintf(name, sizeof(name), "dev-%d", i);
            pr_marauder_pseudo_mac(name, m.mac);
            CHECK((m.mac[0] & 0x02) != 0);
            if(pr_sigdb_match(&g_db, &m, &mt)) {
                CHECK(false); /* nameless msg must not match any OUI/MAC rule */
                break;
            }
        }
    }
}

/* ---------------- TAG signatures ---------------- */

static void test_tag_sigs(void) {
    PrSignature s;
    char buf[100];
    PrMessage m;
    PrMatch mt;

    CHECK(pr_sigdb_parse_line("GLASSES|MED|TAG|Marauder-Meta|Meta device (Marauder)", &s));
    CHECK(s.type == PrSigTag && s.category == PrCatGlasses && s.confidence == PrConfMed);
    CHECK_STR(s.pattern, "marauder-meta");
    CHECK(pr_sigdb_format_line(&s, buf, sizeof(buf)) > 0);
    CHECK_STR(buf, "GLASSES|MED|TAG|marauder-meta|Meta device (Marauder)");
    CHECK_STR(pr_sigtype_token(PrSigTag), "TAG");
    CHECK(!pr_sigdb_parse_line("GLASSES|MED|TAG||x", &s));
    CHECK(!pr_sigdb_parse_line("GLASSES|MED|TAG|0123456789abcdef|x", &s)); /* 16 chars */
    CHECK(pr_sigdb_parse_line("GLASSES|MED|TAG|0123456789abcde|x", &s)); /* 15 chars */

    memset(&m, 0, sizeof(m));
    m.type = PrMsgBle;
    m.rssi = -50;
    pr_marauder_pseudo_mac("whatever", m.mac);
    CHECK(!pr_sigdb_match(&g_db, &m, &mt)); /* no tag, nothing */

    strcpy(m.tag, "marauder-meta");
    CHECK(pr_sigdb_match(&g_db, &m, &mt));
    CHECK(mt.category == PrCatGlasses && mt.confidence == PrConfMed);
    CHECK_STR(mt.reason, "Marauder filter 'meta'");
    CHECK_STR(mt.label, "Meta device (Marauder)");

    strcpy(m.tag, "MARAUDER-FLOCK");
    CHECK(pr_sigdb_match(&g_db, &m, &mt));
    CHECK(mt.category == PrCatAlpr && mt.confidence == PrConfHigh);
    CHECK_STR(mt.reason, "Marauder filter 'flock'");

    strcpy(m.tag, "marauder-other");
    CHECK(!pr_sigdb_match(&g_db, &m, &mt));
    strcpy(m.tag, "marauder-meta2");
    CHECK(!pr_sigdb_match(&g_db, &m, &mt));

    /* applies to other message types too */
    m.type = PrMsgWap;
    strcpy(m.tag, "marauder-flock");
    CHECK(pr_sigdb_match(&g_db, &m, &mt) && mt.category == PrCatAlpr);

    /* generic tag reason */
    {
        PrSignature sg;
        SMALLDB(db, 2, 64);
        CHECK(pr_sigdb_parse_line("DRONE|LOW|TAG|foo|Foo tag", &sg));
        CHECK(pr_sigdb_add(&db, &sg));
        strcpy(m.tag, "FOO");
        CHECK(pr_sigdb_match(&db, &m, &mt));
        CHECK_STR(mt.reason, "Tag 'foo'");
    }

    /* RID stays drone/high regardless of tag rules */
    memset(&m, 0, sizeof(m));
    m.type = PrMsgRid;
    m.transport = 'B';
    strcpy(m.tag, "marauder-meta");
    CHECK(pr_sigdb_match(&g_db, &m, &mt));
    CHECK(mt.category == PrCatDrone && mt.confidence == PrConfHigh);
}

/* ---------------- end-to-end through tracker ---------------- */

static void test_tracker_unknown_rssi(void) {
    PrTracker t;
    PrMessage m;
    PrDevice* d = NULL;
    PrMarauderParser p;
    const PrDevice* top;
    const PrDevice* arr[4];

    pr_tracker_init(&t);
    t.filter.min_rssi = -70;

    /* STA with unknown RSSI passes the min_rssi filter (matches Flock OUI) */
    memset(&m, 0, sizeof(m));
    m.type = PrMsgSta;
    m.rssi_unknown = true;
    CHECK(pr_protocol_parse_mac("70:C9:4E:11:22:33", m.mac));
    CHECK(pr_tracker_ingest(&t, &g_db, &m, 1000, &d) == PrUpdateNew);
    CHECK(d && !d->rssi_known && d->rssi_last == 0 && d->rssi_max == 0 && d->hits == 1);

    /* unknown again: fields untouched */
    CHECK(pr_tracker_ingest(&t, &g_db, &m, 2000, &d) == PrUpdateExisting);
    CHECK(!d->rssi_known && d->rssi_last == 0 && d->hits == 2);

    /* real RSSI: first real value sets both */
    m.rssi_unknown = false;
    m.rssi = -60;
    CHECK(pr_tracker_ingest(&t, &g_db, &m, 3000, &d) == PrUpdateExisting);
    CHECK(d->rssi_known && d->rssi_last == -60 && d->rssi_max == -60);
    m.rssi = -80; /* below min_rssi: filtered */
    CHECK(pr_tracker_ingest(&t, &g_db, &m, 3500, &d) == PrUpdateNone);
    m.rssi = -65;
    CHECK(pr_tracker_ingest(&t, &g_db, &m, 4000, &d) == PrUpdateExisting);
    CHECK(d->rssi_last == -65 && d->rssi_max == -60);
    m.rssi = -55;
    CHECK(pr_tracker_ingest(&t, &g_db, &m, 4500, &d) == PrUpdateExisting);
    CHECK(d->rssi_last == -55 && d->rssi_max == -55);
    /* unknown after known keeps values */
    m.rssi_unknown = true;
    m.rssi = 0;
    CHECK(pr_tracker_ingest(&t, &g_db, &m, 5000, &d) == PrUpdateExisting);
    CHECK(d->rssi_known && d->rssi_last == -55 && d->rssi_max == -55);

    /* sorting: unknown RSSI sorts as -127 within same confidence */
    pr_tracker_clear(&t);
    t.filter.min_rssi = -127;
    memset(&m, 0, sizeof(m));
    m.type = PrMsgSta;
    m.rssi_unknown = true;
    CHECK(pr_protocol_parse_mac("70:C9:4E:00:00:01", m.mac));
    CHECK(pr_tracker_ingest(&t, &g_db, &m, 1, NULL) == PrUpdateNew);
    m.rssi_unknown = false;
    m.rssi = -99;
    CHECK(pr_protocol_parse_mac("70:C9:4E:00:00:02", m.mac));
    CHECK(pr_tracker_ingest(&t, &g_db, &m, 2, NULL) == PrUpdateNew);
    CHECK(pr_tracker_sorted(&t, arr, 4) == 2);
    CHECK(mac_is(arr[0]->mac, "70:c9:4e:00:00:02"));
    CHECK(mac_is(arr[1]->mac, "70:c9:4e:00:00:01"));
    top = pr_tracker_top(&t);
    CHECK(top && mac_is(top->mac, "70:c9:4e:00:00:02"));

    /* Marauder flock: first line then name -> single device, name merged */
    pr_tracker_clear(&t);
    pr_marauder_parser_init(&p);
    CHECK(P(&p, "-58 70:C9:4E:11:22:33", &m) == PrMrdLineMessage);
    CHECK(pr_tracker_ingest(&t, &g_db, &m, 10, &d) == PrUpdateNew);
    CHECK(P(&p, " Name: Penguin-1234", &m) == PrMrdLineMessage);
    CHECK(pr_tracker_ingest(&t, &g_db, &m, 11, &d) == PrUpdateExisting);
    CHECK(pr_tracker_count(&t, PrCatNone) == 1);
    CHECK_STR(d->name, "Penguin-1234");
    CHECK(d->category == PrCatAlpr && d->confidence == PrConfHigh);

    /* Meta tag end-to-end */
    pr_tracker_clear(&t);
    CHECK(P(&p, "Meta Device: -60  Ray-Ban Meta 0A1B", &m) == PrMrdLineMessage);
    CHECK(pr_tracker_ingest(&t, &g_db, &m, 10, &d) == PrUpdateNew);
    CHECK(d->category == PrCatGlasses && d->confidence == PrConfMed);
    CHECK_STR(d->name, "Ray-Ban Meta 0A1B");
    /* the general BLE scan sees the same device by name too -> same pseudo MAC */
    CHECK(P(&p, "-61 Device: Ray-Ban Meta 0A1B", &m) == PrMrdLineMessage);
    CHECK(pr_tracker_ingest(&t, &g_db, &m, 11, &d) == PrUpdateExisting);
    CHECK(pr_tracker_count(&t, PrCatNone) == 1);

    /* RID */
    pr_tracker_clear(&t);
    CHECK(P(&p, RID_FIXTURE, &m) == PrMrdLineMessage);
    CHECK(pr_tracker_ingest(&t, &g_db, &m, 10, &d) == PrUpdateNew);
    CHECK(d->category == PrCatDrone && d->has_rid && d->rid.lat_e7 == 407128000);

    /* Axon name via general BLE */
    pr_tracker_clear(&t);
    CHECK(P(&p, "-71 Device: Axon Body 3 X60A1234", &m) == PrMrdLineMessage);
    CHECK(pr_tracker_ingest(&t, &g_db, &m, 10, &d) == PrUpdateNew);
    CHECK(d->category == PrCatBodycam);

    /* Wi-Fi drone SSID + hidden AP */
    pr_tracker_clear(&t);
    CHECK(P(&p, "-62 Ch: 6 60:60:1f:aa:bb:cc ESSID: TELLO-ABC123 64 00 ", &m) == PrMrdLineMessage);
    CHECK(pr_tracker_ingest(&t, &g_db, &m, 10, &d) == PrUpdateNew);
    CHECK(d->category == PrCatDrone);
}

/* ---------------- scheduler ---------------- */

typedef struct {
    char cmds[64][24];
    uint32_t at[64];
    size_t n;
} Log;

static const char* const k_allow[] = {
    "stopscan\n", "info\n", "sniffbt\n", "sniffbt -t meta\n", "sniffbt -t flock\n",
    "remoteid scan\n", "scanall\n"};

static bool allowed(const char* c) {
    for(size_t i = 0; i < sizeof(k_allow) / sizeof(k_allow[0]); i++)
        if(strcmp(c, k_allow[i]) == 0) return true;
    return false;
}

/* Run the scheduler. When the "info" command is sent, `reply` (if any) lines are
 * fed to the parser after reply_delay_ms. Returns log. Stops after max_cmds or t_end. */
static void run_sched(
    PrMarauderSched* s,
    PrMarauderParser* p,
    const char* const* reply,
    size_t reply_n,
    uint32_t reply_delay_ms,
    uint32_t t0,
    uint32_t duration_ms,
    size_t max_cmds,
    Log* log) {
    char cmd[32];
    uint32_t info_sent = 0;
    bool info_pending = false, replied = false;
    PrMessage m;
    log->n = 0;
    for(uint32_t dt = 0; dt <= duration_ms && log->n < max_cmds; dt += 50) {
        uint32_t now = t0 + dt;
        size_t len;
        if(info_pending && !replied && (uint32_t)(now - info_sent) >= reply_delay_ms) {
            for(size_t i = 0; i < reply_n; i++) P(p, reply[i], &m);
            replied = true;
        }
        len = pr_marauder_sched_tick(s, &p->info, now, cmd, sizeof(cmd));
        if(len) {
            CHECK(len == strlen(cmd));
            CHECK(cmd[len - 1] == '\n');
            CHECK(allowed(cmd));
            strcpy(log->cmds[log->n], cmd);
            log->at[log->n] = now;
            log->n++;
            if(strcmp(cmd, "info\n") == 0) {
                info_sent = now;
                info_pending = true;
            }
        }
    }
}

static bool seq_is(const Log* l, const char* const* exp, size_t n) {
    if(l->n < n) {
        printf("  log too short: %zu < %zu\n", l->n, n);
        return false;
    }
    for(size_t i = 0; i < n; i++) {
        char e[32];
        snprintf(e, sizeof(e), "%s\n", exp[i]);
        if(strcmp(l->cmds[i], e) != 0) {
            printf("  seq[%zu]: got \"%s\" want \"%s\"\n", i, l->cmds[i], exp[i]);
            return false;
        }
    }
    return true;
}

static void test_sched_basics(void) {
    PrMarauderSchedConfig c;
    PrMarauderSched s;
    char cmd[32];
    char tiny[4];

    pr_marauder_sched_default_config(&c, true, true);
    CHECK(c.want_ble && c.want_wifi);
    CHECK(c.dwell_ms[PrMrdStepBle] == 8000 && c.dwell_ms[PrMrdStepMeta] == 6000);
    CHECK(c.dwell_ms[PrMrdStepFlock] == 4000 && c.dwell_ms[PrMrdStepRid] == 8000);
    CHECK(c.dwell_ms[PrMrdStepWifi] == 10000);
    CHECK(c.settle_ms == 700 && c.info_timeout_ms == 2500);

    CHECK_STR(pr_marauder_step_command(PrMrdStepBle), "sniffbt");
    CHECK_STR(pr_marauder_step_command(PrMrdStepMeta), "sniffbt -t meta");
    CHECK_STR(pr_marauder_step_command(PrMrdStepFlock), "sniffbt -t flock");
    CHECK_STR(pr_marauder_step_command(PrMrdStepRid), "remoteid scan");
    CHECK_STR(pr_marauder_step_command(PrMrdStepWifi), "scanall");
    CHECK_STR(pr_marauder_step_command(PrMrdStepNone), "");
    CHECK_STR(pr_marauder_step_label(PrMrdStepBle), "BLE ");
    CHECK_STR(pr_marauder_step_label(PrMrdStepMeta), "META");
    CHECK_STR(pr_marauder_step_label(PrMrdStepFlock), "FLCK");
    CHECK_STR(pr_marauder_step_label(PrMrdStepRid), "RID ");
    CHECK_STR(pr_marauder_step_label(PrMrdStepWifi), "WIFI");
    CHECK_STR(pr_marauder_step_label(PrMrdStepNone), "----");

    /* tiny buffer: nothing written, state not advanced */
    pr_marauder_sched_init(&s, &c);
    CHECK(pr_marauder_sched_tick(&s, NULL, 0, tiny, sizeof(tiny)) == 0);
    CHECK(s.phase == PrMrdPhaseInit);
    CHECK(pr_marauder_sched_tick(&s, NULL, 0, cmd, sizeof(cmd)) == 9);
    CHECK_STR(cmd, "stopscan\n");
    CHECK(pr_marauder_sched_tick(&s, NULL, 1, cmd, sizeof(cmd)) == 5);
    CHECK_STR(cmd, "info\n");
    CHECK(s.phase == PrMrdPhaseInfo);
    CHECK(pr_marauder_sched_stop(&s, tiny, sizeof(tiny)) == 0);
    CHECK(s.phase == PrMrdPhaseInfo);
    CHECK(pr_marauder_sched_stop(&s, cmd, sizeof(cmd)) == 9);
    CHECK_STR(cmd, "stopscan\n");
    CHECK(s.phase == PrMrdPhaseStopped);
    CHECK(pr_marauder_sched_tick(&s, NULL, 100000, cmd, sizeof(cmd)) == 0);
    CHECK(pr_marauder_sched_tick(NULL, NULL, 0, cmd, sizeof(cmd)) == 0);
}

static void test_sched_full_v121(void) {
    static const char* const reply[] = {"Firmware: Marauder", "Version: v1.21.0"};
    static const char* const exp[] = {
        "stopscan", "info", "stopscan", "sniffbt", "stopscan", "sniffbt -t meta", "stopscan",
        "sniffbt -t flock", "stopscan", "remoteid scan", "stopscan", "scanall", "stopscan",
        "sniffbt", "stopscan", "sniffbt -t meta"};
    PrMarauderSchedConfig c;
    PrMarauderSched s;
    PrMarauderParser p;
    Log log;

    pr_marauder_sched_default_config(&c, true, true);
    pr_marauder_sched_init(&s, &c);
    pr_marauder_parser_init(&p);
    run_sched(&s, &p, reply, 2, 300, 1000, 200000, 16, &log);
    CHECK(seq_is(&log, exp, 16));
    CHECK(s.cycles == 1);

    /* timing: info at +50 (second call), start after banner, settle 700, dwell 8000 */
    CHECK(log.at[1] - log.at[0] == 50);
    CHECK(log.at[2] - log.at[1] >= 300 && log.at[2] - log.at[1] <= 400); /* banner reply */
    CHECK(log.at[3] - log.at[2] >= 700 && log.at[3] - log.at[2] <= 750);
    CHECK(log.at[4] - log.at[3] >= 8000 && log.at[4] - log.at[3] <= 8050);
    CHECK(log.at[6] - log.at[5] >= 6000 && log.at[6] - log.at[5] <= 6050);
    CHECK(log.at[8] - log.at[7] >= 4000 && log.at[8] - log.at[7] <= 4050);
    CHECK(log.at[10] - log.at[9] >= 8000 && log.at[10] - log.at[9] <= 8050);
    CHECK(log.at[12] - log.at[11] >= 10000 && log.at[12] - log.at[11] <= 10050);
}

static void test_sched_variants(void) {
    PrMarauderSchedConfig c;
    PrMarauderSched s;
    PrMarauderParser p;
    Log log;

    /* (b) v1.14.3: no remoteid */
    {
        static const char* const reply[] = {"Version: v1.14.3"};
        static const char* const exp[] = {
            "stopscan", "info", "stopscan", "sniffbt", "stopscan", "sniffbt -t meta", "stopscan",
            "sniffbt -t flock", "stopscan", "scanall", "stopscan", "sniffbt"};
        pr_marauder_sched_default_config(&c, true, true);
        pr_marauder_sched_init(&s, &c);
        pr_marauder_parser_init(&p);
        run_sched(&s, &p, reply, 1, 100, 0, 200000, 12, &log);
        CHECK(seq_is(&log, exp, 12));
    }
    /* (c) bt unsupported on v1.21: only scanall + remoteid */
    {
        static const char* const reply[] = {
            "Firmware: Marauder", "Version: v1.21.0", "Hardware: S2 Mini", "Bluetooth not supported"};
        static const char* const exp[] = {
            "stopscan", "info", "stopscan", "remoteid scan", "stopscan", "scanall", "stopscan",
            "remoteid scan", "stopscan", "scanall"};
        pr_marauder_sched_default_config(&c, true, true);
        pr_marauder_sched_init(&s, &c);
        pr_marauder_parser_init(&p);
        run_sched(&s, &p, reply, 4, 100, 0, 200000, 10, &log);
        CHECK(seq_is(&log, exp, 10));
    }
    /* (c2) bt unsupported on v1.14.3: scanall only */
    {
        static const char* const reply[] = {"Version: v1.14.3", "Bluetooth not supported"};
        static const char* const exp[] = {
            "stopscan", "info", "stopscan", "scanall", "stopscan", "scanall", "stopscan", "scanall"};
        pr_marauder_sched_default_config(&c, true, true);
        pr_marauder_sched_init(&s, &c);
        pr_marauder_parser_init(&p);
        run_sched(&s, &p, reply, 2, 100, 0, 200000, 8, &log);
        CHECK(seq_is(&log, exp, 8));
        CHECK(s.cycles >= 1);
    }
    /* (d) no banner: timeout (2500 ms), version 0 => no remoteid */
    {
        static const char* const exp[] = {
            "stopscan", "info", "stopscan", "sniffbt", "stopscan", "sniffbt -t meta", "stopscan",
            "sniffbt -t flock", "stopscan", "scanall", "stopscan", "info"};
        /* banner still unknown after a full cycle -> `info` is asked again */
        pr_marauder_sched_default_config(&c, true, true);
        pr_marauder_sched_init(&s, &c);
        pr_marauder_parser_init(&p);
        run_sched(&s, &p, NULL, 0, 0, 5000, 200000, 12, &log);
        CHECK(seq_is(&log, exp, 12));
        CHECK(log.at[2] - log.at[1] >= 2500 && log.at[2] - log.at[1] <= 2550);
    }
    /* (e) BLE only, v1.21: ble/meta/flock/rid, no scanall */
    {
        static const char* const reply[] = {"Version: v1.21.0"};
        static const char* const exp[] = {
            "stopscan", "info", "stopscan", "sniffbt", "stopscan", "sniffbt -t meta", "stopscan",
            "sniffbt -t flock", "stopscan", "remoteid scan", "stopscan", "sniffbt"};
        pr_marauder_sched_default_config(&c, true, false);
        pr_marauder_sched_init(&s, &c);
        pr_marauder_parser_init(&p);
        run_sched(&s, &p, reply, 1, 100, 0, 200000, 12, &log);
        CHECK(seq_is(&log, exp, 12));
        for(size_t i = 0; i < log.n; i++) CHECK(strcmp(log.cmds[i], "scanall\n") != 0);
    }
    /* (f) Wi-Fi only, v1.21: rid + scanall */
    {
        static const char* const reply[] = {"Version: v1.21.0"};
        static const char* const exp[] = {
            "stopscan", "info", "stopscan", "remoteid scan", "stopscan", "scanall", "stopscan",
            "remoteid scan"};
        pr_marauder_sched_default_config(&c, false, true);
        pr_marauder_sched_init(&s, &c);
        pr_marauder_parser_init(&p);
        run_sched(&s, &p, reply, 1, 100, 0, 200000, 8, &log);
        CHECK(seq_is(&log, exp, 8));
        for(size_t i = 0; i < log.n; i++) CHECK(strstr(log.cmds[i], "sniffbt") == NULL);
    }
    /* Wi-Fi only, old firmware: scanall only */
    {
        static const char* const reply[] = {"Version: v1.14.3"};
        static const char* const exp[] = {"stopscan", "info", "stopscan", "scanall", "stopscan", "scanall"};
        pr_marauder_sched_default_config(&c, false, true);
        pr_marauder_sched_init(&s, &c);
        pr_marauder_parser_init(&p);
        run_sched(&s, &p, reply, 1, 100, 0, 200000, 6, &log);
        CHECK(seq_is(&log, exp, 6));
    }
    /* dwell 0 skips a step */
    {
        static const char* const reply[] = {"Version: v1.21.0"};
        static const char* const exp[] = {
            "stopscan", "info", "stopscan", "sniffbt", "stopscan", "sniffbt -t flock", "stopscan",
            "remoteid scan", "stopscan", "scanall", "stopscan", "sniffbt"};
        pr_marauder_sched_default_config(&c, true, true);
        c.dwell_ms[PrMrdStepMeta] = 0;
        pr_marauder_sched_init(&s, &c);
        pr_marauder_parser_init(&p);
        run_sched(&s, &p, reply, 1, 100, 0, 200000, 12, &log);
        CHECK(seq_is(&log, exp, 12));
    }
    /* nothing eligible: idles, sends nothing more, no crash, recovers if config allows */
    {
        static const char* const reply[] = {"Version: v1.14.3"};
        pr_marauder_sched_default_config(&c, false, false);
        pr_marauder_sched_init(&s, &c);
        pr_marauder_parser_init(&p);
        run_sched(&s, &p, reply, 1, 100, 0, 100000, 64, &log);
        CHECK(log.n == 3); /* stopscan, info, stopscan; then idle */
        CHECK(s.phase == PrMrdPhaseSettle);
        s.cfg.want_wifi = true;
        {
            char cmd[32];
            uint32_t t = 200000;
            size_t got = 0;
            for(int i = 0; i < 200 && !got; i++, t += 50) {
                got = pr_marauder_sched_tick(&s, &p.info, t, cmd, sizeof(cmd));
            }
            CHECK(got && strcmp(cmd, "scanall\n") == 0);
        }
    }
    /* (g) stop() */
    {
        char cmd[32];
        static const char* const reply[] = {"Version: v1.21.0"};
        pr_marauder_sched_default_config(&c, true, true);
        pr_marauder_sched_init(&s, &c);
        pr_marauder_parser_init(&p);
        run_sched(&s, &p, reply, 1, 100, 0, 5000, 64, &log);
        CHECK(s.phase == PrMrdPhaseRun);
        CHECK(pr_marauder_sched_stop(&s, cmd, sizeof(cmd)) == 9);
        CHECK_STR(cmd, "stopscan\n");
        CHECK(s.phase == PrMrdPhaseStopped);
        CHECK(pr_marauder_sched_tick(&s, &p.info, 999999, cmd, sizeof(cmd)) == 0);
    }
}

/* Banner missed at boot, answered on the re-sent `info`: Remote ID gets enabled. */
static void test_sched_late_banner(void) {
    PrMarauderSchedConfig c;
    PrMarauderSched s;
    PrMarauderParser p;
    PrMessage m;
    char cmd[32];
    int infos = 0;
    bool saw_rid = false;
    uint32_t info_at = 0;
    pr_marauder_sched_default_config(&c, true, true);
    pr_marauder_sched_init(&s, &c);
    pr_marauder_parser_init(&p);
    for(uint32_t now = 0; now < 200000 && !saw_rid; now += 50) {
        if(infos == 2 && !p.info.seen_banner && now - info_at >= 200) {
            P(&p, "Firmware: Marauder", &m);
            P(&p, "Version: v1.21.0", &m);
        }
        size_t len = pr_marauder_sched_tick(&s, &p.info, now, cmd, sizeof(cmd));
        if(!len) continue;
        CHECK(allowed(cmd));
        if(strcmp(cmd, "info\n") == 0) {
            infos++;
            info_at = now;
        }
        if(strcmp(cmd, "remoteid scan\n") == 0) {
            saw_rid = true;
            CHECK(infos == 2);
        }
    }
    CHECK(infos == 2);
    CHECK(saw_rid);
}

static void test_sched_wraparound(void) {
    static const char* const reply[] = {"Version: v1.21.0"};
    static const char* const exp[] = {
        "stopscan", "info", "stopscan", "sniffbt", "stopscan", "sniffbt -t meta", "stopscan",
        "sniffbt -t flock", "stopscan", "remoteid scan", "stopscan", "scanall", "stopscan",
        "sniffbt"};
    PrMarauderSchedConfig c;
    PrMarauderSched s;
    PrMarauderParser p;
    Log log;
    pr_marauder_sched_default_config(&c, true, true);
    pr_marauder_sched_init(&s, &c);
    pr_marauder_parser_init(&p);
    /* millisecond counter wraps 2 s into the run */
    run_sched(&s, &p, reply, 1, 100, 0xFFFFFFFFu - 2000u, 200000, 14, &log);
    CHECK(seq_is(&log, exp, 14));
}

static void test_sched_allowlist_all_configs(void) {
    static const uint32_t versions[] = {0, 11403, 11800, 12100};
    unsigned combos = 0;
    for(int ble = 0; ble < 2; ble++)
        for(int wifi = 0; wifi < 2; wifi++)
            for(int banner = 0; banner < 2; banner++)
                for(int bt_unsup = 0; bt_unsup < 2; bt_unsup++)
                    for(size_t v = 0; v < 4; v++) {
                        PrMarauderSchedConfig c;
                        PrMarauderSched s;
                        PrMarauderInfo info;
                        char cmd[32];
                        uint32_t t = (combos & 1) ? 0xFFFFF000u : 0u;
                        pr_marauder_sched_default_config(&c, ble, wifi);
                        pr_marauder_sched_init(&s, &c);
                        memset(&info, 0, sizeof(info));
                        info.seen_banner = banner;
                        info.bt_unsupported = bt_unsup;
                        info.version = versions[v];
                        combos++;
                        /* ~10 minutes of simulated time */
                        for(int i = 0; i < 12000; i++, t += 50) {
                            size_t len = pr_marauder_sched_tick(&s, &info, t, cmd, sizeof(cmd));
                            if(len) {
                                if(!allowed(cmd)) {
                                    printf("  bad command \"%s\"\n", cmd);
                                    CHECK(false);
                                    return;
                                }
                                CHECK(len == strlen(cmd));
                                if(strcmp(cmd, "remoteid scan\n") == 0) {
                                    CHECK(info.version >= 11800);
                                }
                                if(strncmp(cmd, "sniffbt", 7) == 0) {
                                    CHECK(ble && !bt_unsup);
                                }
                                if(strcmp(cmd, "scanall\n") == 0) CHECK(wifi);
                            }
                        }
                    }
    CHECK(combos == 64);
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
    static const char* const seeds[] = {
        "Firmware: Marauder", "Version: v1.14.3", "Hardware: Flipper Zero WiFi Dev Board",
        "Bluetooth not supported", "-67 Device: 00:25:df:12:34:56",
        "-71 Device: Axon Body 3 X60A1234", "Meta Device: -60  Ray-Ban Meta 0A1B",
        "Meta Device: -60  c8:11:22:33:44:55", "-58 70:C9:4E:11:22:33", " Name: Penguin-1234",
        " Serial: TN72023022000771",
        "-62 Ch: 6 60:60:1f:aa:bb:cc ESSID: TELLO-ABC123 64 00 ",
        "-80 Ch: 11 d4:13:f8:01:02:03 ESSID:  d4:13:f8:01:02:03 64 00 ",
        "3: sta: 2c:aa:8e:11:22:33 -> ap: aa:bb:cc:dd:ee:ff",
        "4: ap: aa:bb:cc:dd:ee:ff -> sta: 9c:8e:cd:44:55:66", RID_FIXTURE,
        "Starting Bluetooth scan...", "> scanall"};
    static const char alpha[] =
        "0123456789abcdefABCDEF:,.- >#_\t\r\nRIDMetaChESSIDsta:ap:Name:Serial:Device:Version:vlost";
    PrMarauderParser p;
    PrTracker t;
    char line[512];
    PrMessage m;
    unsigned msgs = 0, infos = 0;

    pr_marauder_parser_init(&p);
    pr_tracker_init(&t);
    for(int iter = 0; iter < 20000; iter++) {
        const char* seed = seeds[rnd() % (sizeof(seeds) / sizeof(seeds[0]))];
        size_t n = strlen(seed);
        uint32_t muts = rnd() % 6;
        memcpy(line, seed, n + 1);
        for(uint32_t k = 0; k < muts; k++) {
            uint32_t op = rnd() % 6;
            size_t pos = n ? rnd() % n : 0;
            if(op == 0 && n) line[pos] = (char)(rnd() & 0xFF);
            else if(op == 1 && n) line[pos] = alpha[rnd() % (sizeof(alpha) - 1)];
            else if(op == 2 && n) {
                memmove(line + pos, line + pos + 1, n - pos);
                n--;
            } else if(op == 3 && n + 2 < sizeof(line)) {
                memmove(line + pos + 1, line + pos, n - pos + 1);
                line[pos] = alpha[rnd() % (sizeof(alpha) - 1)];
                n++;
            } else if(op == 4) {
                n = n ? rnd() % (n + 1) : 0;
                line[n] = 0;
            } else if(op == 5 && n + 40 < sizeof(line)) {
                memset(line + n, alpha[rnd() % 20], 30); /* long run */
                n += 30;
            }
            line[n] = 0;
        }
        if(iter % 97 == 0) { /* long junk */
            n = 300 + rnd() % 200;
            for(size_t i = 0; i < n; i++) line[i] = alpha[rnd() % (sizeof(alpha) - 1)];
            line[n] = 0;
        }
        for(int step = 0; step < PrMrdStepCount; step++) {
            PrMrdLineResult r = pr_marauder_parse_line(&p, line, (PrMrdStep)step, &m);
            if(r == PrMrdLineMessage) {
                msgs++;
                CHECK(m.type == PrMsgBle || m.type == PrMsgWap || m.type == PrMsgSta || m.type == PrMsgRid);
                CHECK(strlen(m.name) < PR_NAME_MAX && strlen(m.tag) < PR_TAG_MAX);
                CHECK(strlen(m.rid.uas_id) < sizeof(m.rid.uas_id));
                if(step == 0) pr_tracker_ingest(&t, &g_db, &m, (uint32_t)iter, NULL);
            } else if(r == PrMrdLineInfo) {
                infos++;
            }
        }
        if(iter % 500 == 0) pr_tracker_expire(&t, (uint32_t)iter + 200000);
    }
    printf("  fuzz: %u messages, %u info lines survived\n", msgs, infos);
    CHECK(msgs > 1000);
}

int main(void) {
    CHECK(sigfile_load(&g_db, SIGFILE_DEFAULT, NULL) > 100);

    RUN(test_info);
    RUN(test_chatter);
    RUN(test_ble);
    RUN(test_flock);
    RUN(test_wifi);
    RUN(test_rid);
    RUN(test_pseudo_mac);
    RUN(test_tag_sigs);
    RUN(test_tracker_unknown_rssi);
    RUN(test_sched_basics);
    RUN(test_sched_late_banner);
    RUN(test_sched_full_v121);
    RUN(test_sched_variants);
    RUN(test_sched_wraparound);
    RUN(test_sched_allowlist_all_configs);
    RUN(test_fuzz);
    sigfile_free(&g_db);
    printf("\n%d tests, %d checks, %d failures\n", g_tests, g_checks, g_fail);
    return g_fail ? 1 : 0;
}
