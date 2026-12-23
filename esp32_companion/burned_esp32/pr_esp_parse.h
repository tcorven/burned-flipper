/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 T. Corven
 *
 * Additional permission under GNU GPL version 3 section 7:
 * see esp32_companion/LICENSE-EXCEPTION.md
 */
/*
 * Burned ESP32 companion - pure C++ parsing / formatting layer.
 *
 * NO Arduino.h, NO ESP-IDF: only <cstdint>, <cstring>, <cstdio>, <cstddef>.
 * That lets the exact same code run in the host unit tests (host_tests/).
 *
 * What lives here (see DESIGN.md sections 3 and 7):
 *   - event structs that mirror the wire protocol
 *   - BLE advertising-data (AD structure) parser
 *   - 802.11 frame parser (beacon, probe response, data, NAN action)
 *   - ASTM F3411 Open Drone ID (Remote ID) decoder
 *   - string sanitizer, MAC formatter, line formatters (with *HH checksum)
 *   - command-line parser for the Flipper -> ESP32 direction
 *   - dedup table
 *
 * Every parser treats its input as hostile: all reads are bounds checked and
 * a truncated or malformed frame simply yields less (or no) information.
 */
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

/* ---- limits (must match flipper_app/core/pr_types.h) -------------------- */
#define PR_E_NAME_MAX 33   /* 32 chars + NUL */
#define PR_E_UASID_MAX 21  /* 20 chars + NUL */
#define PR_E_MAX_UUIDS 6
#define PR_E_MAX_IEOUIS 4
#define PR_E_STR_LEN 32    /* sanitized string length limit */
#define PR_E_LINE_MAX 255  /* longest line we ever emit (without '\n') */

/* ---- events -------------------------------------------------------------- */

/* Decoded ASTM F3411 data. Coordinates are degrees * 1e7. */
struct RidData {
    bool has_id;
    char uas_id[PR_E_UASID_MAX];
    bool has_loc;
    int32_t lat_e7;
    int32_t lon_e7;
    bool has_alt;
    int16_t alt_m;
    bool has_op;
    int32_t op_lat_e7;
    int32_t op_lon_e7;
};

struct BleEvent {
    uint8_t mac[6];
    int8_t rssi;
    bool random_addr; /* 'R' on the wire, 'P' otherwise */
    bool has_cid;
    uint16_t cid;
    uint8_t uuid_count;
    uint16_t uuids[PR_E_MAX_UUIDS];
    char name[PR_E_NAME_MAX]; /* sanitized, "" if none */
    bool has_rid;             /* the advert carried Open Drone ID service data */
    RidData rid;
};

struct WapEvent {
    uint8_t bssid[6];
    int8_t rssi;
    uint8_t channel;
    char ssid[PR_E_NAME_MAX]; /* sanitized, "" = hidden */
    uint8_t ieoui_count;
    uint32_t ieouis[PR_E_MAX_IEOUIS]; /* 0xAABBCC */
};

struct StaEvent {
    uint8_t mac[6];
    int8_t rssi;
    uint8_t channel;
    uint8_t bssid[6];
};

struct RidEvent {
    uint8_t mac[6];
    int8_t rssi;
    char transport; /* 'B' BLE, 'W' Wi-Fi beacon, 'N' Wi-Fi NAN */
    RidData rid;
};

/* One 802.11 frame can yield several events (beacon -> WAP + RID). */
struct WifiParseResult {
    bool has_wap;
    bool has_sta;
    bool has_rid;
    WapEvent wap;
    StaEvent sta;
    RidEvent rid;
};

/* ---- helpers ------------------------------------------------------------- */

/* XOR of `len` bytes. */
uint8_t pr_esp_checksum(const char* data, size_t len);

/* "AA:BB:CC:DD:EE:FF"; out must hold 18 bytes. */
void pr_fmt_mac(const uint8_t mac[6], char out[18]);

/*
 * Sanitize `srclen` bytes of `src` into dst (NUL terminated).
 * Bytes outside 0x20..0x7E and ',' '*' '$' become '_'. At most
 * min(PR_E_STR_LEN, dstsize-1) characters are written. Returns chars written.
 */
size_t pr_sanitize(char* dst, size_t dstsize, const char* src, size_t srclen);

/* ---- Open Drone ID ------------------------------------------------------- */
#define PR_ODID_MSG_LEN 25

/* Decode ONE 25-byte message (types 0, 1, 4; others ignored) into rid.
 * Returns true if it contributed data. */
bool pr_odid_decode_message(const uint8_t* msg, size_t len, RidData* rid);

/* Decode a message pack (0xF header, size 25, count 1..9). */
bool pr_odid_decode_pack(const uint8_t* p, size_t len, RidData* rid);

/* Auto-detect: pack if the high nibble of byte 0 is 0xF, else single message.
 * `rid` must be zeroed by the caller. Returns true if any data was decoded. */
bool pr_odid_decode(const uint8_t* p, size_t len, RidData* rid);

/* ---- parsers ------------------------------------------------------------- */

/*
 * Parse raw BLE AD bytes (what BLEAdvertisedDevice::getPayload() returns).
 * Zeroes *ev first and fills cid / uuids / name / rid. The caller then sets
 * mac, rssi and random_addr. Returns false only for null arguments.
 */
bool pr_parse_ble_adv(const uint8_t* ad, size_t len, BleEvent* ev);

/*
 * Parse one 802.11 frame (starting at the Frame Control field, WITHOUT the
 * 4-byte FCS). rx_channel is the primary channel the radio was on (used for
 * STA / NAN and when a beacon has no DS Parameter Set IE).
 * Returns true if at least one event was produced.
 */
bool pr_parse_wifi_frame(const uint8_t* frame, size_t len, int8_t rssi, uint8_t rx_channel,
                         WifiParseResult* out);

/* ---- line formatters ----------------------------------------------------- */
/* Each writes "$PR,...*HH\n" (+NUL) into buf and returns the length excluding
 * the NUL, or 0 if buf is too small. */
size_t pr_fmt_hello(char* buf, size_t size, const char* fw, const char* chip, const char* caps);
size_t pr_fmt_ble(char* buf, size_t size, const BleEvent& ev);
size_t pr_fmt_wap(char* buf, size_t size, const WapEvent& ev);
size_t pr_fmt_sta(char* buf, size_t size, const StaEvent& ev);
size_t pr_fmt_rid(char* buf, size_t size, const RidEvent& ev);
size_t pr_fmt_stat(char* buf, size_t size, uint32_t uptime_s, uint32_t ble, uint32_t wifi,
                   uint32_t dropped);

/* ---- commands (Flipper -> ESP32) ---------------------------------------- */
enum PrCmdType { PR_CMD_NONE = 0, PR_CMD_START, PR_CMD_STOP, PR_CMD_PING };

struct PrCommand {
    PrCmdType type;
    char mode; /* 'A' 'B' 'W' for START, else 0 */
};

/* Parse "$PR,CMD,START,A[*HH]" etc. (no newline needed; CR/LF tolerated).
 * Checksum optional, verified when present. */
bool pr_parse_command(const char* line, PrCommand* out);

/* ---- dedup --------------------------------------------------------------- */
enum PrLineType : uint8_t { PR_LT_BLE = 1, PR_LT_WAP = 2, PR_LT_STA = 3, PR_LT_RID = 4 };

struct PrDedupKey {
    uint8_t mac[6];
    uint8_t type; /* PrLineType */
};

/* 64-entry table keyed by MAC + line type; LRU replacement. */
class PrDedup {
public:
    static const int kSize = 64;

    explicit PrDedup(uint32_t interval_ms = 1000);
    void clear();
    /* True if this key has not been emitted in the last interval_ms. */
    bool shouldEmit(const PrDedupKey& key, uint32_t now_ms);

private:
    struct Entry {
        PrDedupKey key;
        uint32_t last_emit;
        uint32_t last_seen;
        bool used;
    };
    Entry e_[kSize];
    uint32_t interval_;
};
