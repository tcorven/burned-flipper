/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 T. Corven
 *
 * Additional permission under GNU GPL version 3 section 7:
 * see esp32_companion/LICENSE-EXCEPTION.md
 */
// Format sample lines with the ESP32 formatters and parse them with the
// Flipper core parser (flipper_app/core/pr_protocol.c, plain C).
#include "pr_esp_parse.h"
#include "pr_protocol.h"

#include <cstdlib>
#include <string>

static int g_fail = 0;
#define CHECK(c)                                                           \
    do {                                                                   \
        if(!(c)) {                                                         \
            g_fail++;                                                      \
            printf("FAIL line %d: %s\n  line: %s\n", __LINE__, #c, cur);   \
        }                                                                  \
    } while(0)

static char cur[300];

static const char* strip(char* l) { // remove trailing \n, as the assembler would
    size_t n = strlen(l);
    if(n && l[n - 1] == '\n') l[n - 1] = 0;
    strcpy(cur, l);
    return cur;
}

int main() {
    char buf[300];
    PrMessage m;

    pr_fmt_hello(buf, sizeof(buf), "1.0.0", "ESP32-S3", "WB");
    CHECK(pr_protocol_parse_line(strip(buf), &m));
    CHECK(m.type == PrMsgHello && !strcmp(m.fw_version, "1.0.0") && !strcmp(m.chip, "ESP32-S3") &&
          !strcmp(m.caps, "WB"));

    BleEvent b;
    const uint8_t ad[] = {0x02, 0x01, 0x06, 0x06, 0xFF, 0x53, 0x0D, 1, 2, 3,
                          0x05, 0x03, 0x5F, 0xFD, 0x0A, 0x18, 0x08, 0x09, 'R', 'a', 'y', '-', 'B', 'a', 'n'};
    pr_parse_ble_adv(ad, sizeof(ad), &b);
    const uint8_t mac[6] = {0x6A, 0x11, 0x22, 0x33, 0x44, 0x55};
    memcpy(b.mac, mac, 6);
    b.rssi = -70;
    b.random_addr = true;
    pr_fmt_ble(buf, sizeof(buf), b);
    CHECK(pr_protocol_parse_line(strip(buf), &m));
    CHECK(m.type == PrMsgBle && memcmp(m.mac, mac, 6) == 0 && m.rssi == -70 && m.addr_random);
    CHECK(m.has_cid && m.cid == 0x0D53 && m.uuid_count == 2 && m.uuids[0] == 0xFD5F &&
          m.uuids[1] == 0x180A && !strcmp(m.name, "Ray-Ban"));

    // BLE with nothing: P, '-' fields
    BleEvent e;
    memset(&e, 0, sizeof(e));
    const uint8_t mac2[6] = {0x00, 0x25, 0xDF, 0x12, 0x34, 0x56};
    memcpy(e.mac, mac2, 6);
    e.rssi = -61;
    pr_fmt_ble(buf, sizeof(buf), e);
    CHECK(pr_protocol_parse_line(strip(buf), &m));
    CHECK(m.type == PrMsgBle && !m.addr_random && !m.has_cid && m.uuid_count == 0 && m.name[0] == 0);

    WapEvent w;
    memset(&w, 0, sizeof(w));
    const uint8_t bssid[6] = {0x60, 0x60, 0x1F, 0xAA, 0xBB, 0xCC};
    memcpy(w.bssid, bssid, 6);
    w.rssi = -55;
    w.channel = 6;
    strcpy(w.ssid, "TELLO-ABC123");
    w.ieoui_count = 2;
    w.ieouis[0] = 0x263712;
    w.ieouis[1] = 0xFA0BBC;
    pr_fmt_wap(buf, sizeof(buf), w);
    CHECK(pr_protocol_parse_line(strip(buf), &m));
    CHECK(m.type == PrMsgWap && memcmp(m.mac, bssid, 6) == 0 && m.rssi == -55 && m.channel == 6 &&
          !strcmp(m.name, "TELLO-ABC123") && m.ieoui_count == 2 && m.ieouis[0] == 0x263712 &&
          m.ieouis[1] == 0xFA0BBC);
    w.ssid[0] = 0;
    w.ieoui_count = 0;
    w.channel = 11;
    pr_fmt_wap(buf, sizeof(buf), w);
    CHECK(pr_protocol_parse_line(strip(buf), &m));
    CHECK(m.type == PrMsgWap && m.name[0] == 0 && m.ieoui_count == 0 && m.channel == 11);

    StaEvent s;
    const uint8_t sm[6] = {0x02, 0x11, 0x22, 0x33, 0x44, 0x55};
    memcpy(s.mac, sm, 6);
    memcpy(s.bssid, bssid, 6);
    s.rssi = -48;
    s.channel = 6;
    pr_fmt_sta(buf, sizeof(buf), s);
    CHECK(pr_protocol_parse_line(strip(buf), &m));
    CHECK(m.type == PrMsgSta && memcmp(m.mac, sm, 6) == 0 && memcmp(m.bssid, bssid, 6) == 0 &&
          m.rssi == -48 && m.channel == 6);

    RidEvent r;
    memset(&r, 0, sizeof(r));
    memcpy(r.mac, mac, 6);
    r.rssi = -80;
    r.transport = 'B';
    r.rid.has_id = true;
    strcpy(r.rid.uas_id, "1581F5FKD229400000");
    r.rid.has_loc = true;
    r.rid.lat_e7 = 407128000;
    r.rid.lon_e7 = -740060000;
    r.rid.has_alt = true;
    r.rid.alt_m = 120;
    r.rid.has_op = true;
    r.rid.op_lat_e7 = 407120000;
    r.rid.op_lon_e7 = -740050000;
    pr_fmt_rid(buf, sizeof(buf), r);
    CHECK(pr_protocol_parse_line(strip(buf), &m));
    CHECK(m.type == PrMsgRid && m.transport == 'B' && m.rssi == -80 &&
          !strcmp(m.rid.uas_id, "1581F5FKD229400000") && m.rid.has_location &&
          m.rid.lat_e7 == 407128000 && m.rid.lon_e7 == -740060000 && m.rid.alt_m == 120 &&
          m.rid.has_operator && m.rid.op_lat_e7 == 407120000 && m.rid.op_lon_e7 == -740050000);
    r.transport = 'N';
    r.rid.has_loc = false;
    r.rid.has_op = false;
    r.rid.has_id = false;
    pr_fmt_rid(buf, sizeof(buf), r);
    CHECK(pr_protocol_parse_line(strip(buf), &m));
    CHECK(m.type == PrMsgRid && m.transport == 'N' && !m.rid.has_location && !m.rid.has_operator &&
          m.rid.uas_id[0] == 0);

    pr_fmt_stat(buf, sizeof(buf), 12, 345, 6789, 2);
    CHECK(pr_protocol_parse_line(strip(buf), &m));
    CHECK(m.type == PrMsgStat && m.uptime_s == 12 && m.ble_seen == 345 && m.wifi_seen == 6789 &&
          m.dropped == 2);

    // Flipper-built commands must parse with our command parser
    char cmd[64];
    PrCommand c;
    pr_protocol_build_command(cmd, sizeof(cmd), "START", "A");
    CHECK((strcpy(cur, cmd), pr_parse_command(cmd, &c) && c.type == PR_CMD_START && c.mode == 'A'));
    pr_protocol_build_command(cmd, sizeof(cmd), "STOP", nullptr);
    CHECK((strcpy(cur, cmd), pr_parse_command(cmd, &c) && c.type == PR_CMD_STOP));
    pr_protocol_build_command(cmd, sizeof(cmd), "PING", nullptr);
    CHECK((strcpy(cur, cmd), pr_parse_command(cmd, &c) && c.type == PR_CMD_PING));

    // sanitized hostile names still parse (no commas / stars leak)
    BleEvent h;
    memset(&h, 0, sizeof(h));
    pr_sanitize(h.name, sizeof(h.name), "a,b*c$d\x01", 8);
    pr_fmt_ble(buf, sizeof(buf), h);
    CHECK(pr_protocol_parse_line(strip(buf), &m) && !strcmp(m.name, "a_b_c_d_"));

    printf(g_fail ? "cross-check FAILED (%d)\n" : "cross-check OK\n", g_fail);
    return g_fail ? 1 : 0;
}
