/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 T. Corven
 */
/*
 * Burned — shared core types.
 *
 * Everything under core/ is plain C99 (stdint/stdbool/string/stdio/stdlib only).
 * NO furi / furi_hal / gui includes are allowed here, so the core can be
 * compiled and unit-tested on a normal PC (see host_tests/).
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PR_MAC_LEN      6
#define PR_NAME_MAX     33 /* 32 chars + NUL: BLE local name, SSID or UAS ID */
#define PR_MAX_UUIDS    6 /* 16-bit service UUIDs kept per BLE advert */
#define PR_MAX_IEOUIS   4 /* vendor-specific IE OUIs kept per beacon */
#define PR_LABEL_MAX    24 /* human label of a signature, e.g. "Axon bodycam/Taser" */
#define PR_PATTERN_MAX  24 /* NAME / SSID substring pattern (stored lowercase) */
#define PR_REASON_MAX   40 /* "why it matched", e.g. "BLE company ID 0x0D53" */
#define PR_LINE_MAX     256 /* longest protocol line accepted (without CR/LF) */
#define PR_MAX_DEVICES  48 /* tracked (matched) devices */
#define PR_TAG_MAX      16 /* backend verdict tag incl. NUL, e.g. "marauder-flock" */

/* Device categories. Order matters: used as array index and bit index. */
typedef enum {
    PrCatNone = 0,
    PrCatBodycam, /* body-worn cameras + linked gear (Axon, Digital Ally, ...) */
    PrCatGlasses, /* camera-equipped smart/AI glasses */
    PrCatVehicle, /* MDT/MDC, in-vehicle routers & police vehicle gear */
    PrCatDrone, /* UAS: Remote ID, DJI/Parrot/Skydio radios */
    PrCatHiddenCam, /* IP / covert cameras, cheap Wi-Fi cam modules */
    PrCatAlpr, /* ALPR / fixed surveillance (Flock, Vigilant, ShotSpotter) */
    PrCatCount,
} PrCategory;

typedef enum {
    PrConfNone = 0,
    PrConfLow, /* generic chipset / keyword: many innocent devices match */
    PrConfMed, /* vendor known to make this class of device, but not only it */
    PrConfHigh, /* identifier essentially unique to this class of device */
} PrConfidence;

/* Where an observation came from. */
typedef enum {
    PrSrcBle = 0,
    PrSrcWifiAp, /* 802.11 beacon / probe response (an access point) */
    PrSrcWifiSta, /* 802.11 data frame sent by a client station */
    PrSrcRemoteId, /* decoded ASTM F3411 drone Remote ID */
} PrSource;

typedef enum {
    PrSigOui = 0, /* first 3 bytes of MAC/BSSID, e.g. 00:25:DF */
    PrSigMac, /* full 6-byte MAC */
    PrSigCid, /* BLE manufacturer-specific data company ID (16 bit) */
    PrSigSvc, /* BLE 16-bit service UUID (list or service data) */
    PrSigName, /* BLE local name, case-insensitive substring */
    PrSigSsid, /* Wi-Fi SSID, case-insensitive substring */
    PrSigIeOui, /* OUI of an 802.11 vendor-specific IE (tag 221) in a beacon */
    PrSigTag, /* exact (case-insensitive) match on PrMessage.tag: a verdict made by the
               * scanner backend itself, e.g. "marauder-meta" from Marauder's
               * `sniffbt -t meta` filter */
    PrSigTypeCount,
} PrSigType;

/* ASTM F3411 Remote ID data decoded by the ESP32. Coordinates are degrees*1e7. */
typedef struct {
    char uas_id[21]; /* serial / registration ID, "" if unknown */
    bool has_location;
    int32_t lat_e7;
    int32_t lon_e7;
    int16_t alt_m; /* geodetic or baro altitude, metres; valid if has_location */
    bool has_operator;
    int32_t op_lat_e7;
    int32_t op_lon_e7;
} PrRidInfo;

typedef enum {
    PrMsgNone = 0,
    PrMsgHello,
    PrMsgBle,
    PrMsgWap,
    PrMsgSta,
    PrMsgRid,
    PrMsgStat,
} PrMsgType;

/* One parsed line from the ESP32. Only fields relevant to `type` are valid. */
typedef struct {
    PrMsgType type;

    /* BLE / WAP / STA / RID */
    uint8_t mac[PR_MAC_LEN]; /* BLE addr, AP BSSID, STA addr, RID source.
                              * Backends that don't report an address (Marauder prints
                              * a BLE *name* instead of the MAC, or a drone UAS ID) put a
                              * pseudo-MAC here: see pr_marauder_pseudo_mac(). */
    int8_t rssi;
    bool rssi_unknown; /* true: backend gave no RSSI (Marauder station lines).
                        * Tracker skips the min_rssi filter and keeps old values. */
    char tag[PR_TAG_MAX]; /* backend verdict tag, "" if none (matched by TAG signatures) */

    /* BLE */
    bool addr_random; /* 'R' in protocol: OUI matching must be skipped */
    bool has_cid;
    uint16_t cid;
    uint8_t uuid_count;
    uint16_t uuids[PR_MAX_UUIDS];

    /* BLE name or Wi-Fi SSID ("" if none) */
    char name[PR_NAME_MAX];

    /* WAP / STA */
    uint8_t channel;
    uint8_t ieoui_count;
    uint32_t ieouis[PR_MAX_IEOUIS]; /* 0xAABBCC */
    uint8_t bssid[PR_MAC_LEN]; /* STA: AP it talks to */

    /* RID */
    char transport; /* 'B' BLE, 'W' Wi-Fi beacon, 'N' Wi-Fi NAN */
    PrRidInfo rid;

    /* HELLO */
    char fw_version[12];
    char chip[12];
    char caps[8]; /* "W", "B", "WB" ... */

    /* STAT */
    uint32_t uptime_s;
    uint32_t ble_seen;
    uint32_t wifi_seen;
    uint32_t dropped;
} PrMessage;

#ifdef __cplusplus
}
#endif
