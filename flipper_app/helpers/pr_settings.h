/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 T. Corven
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <storage/storage.h>
#include "../core/pr_tracker.h"

#define PR_SETTINGS_PATH APP_DATA_PATH("settings.conf")

typedef enum {
    PrUartAuto = 0, /* Momentum "ESP channel" setting */
    PrUartUsart, /* pins 13/14 */
    PrUartLpuart, /* pins 15/16 */
    PrUartCount,
} PrUartChoice;

typedef enum {
    PrScanAll = 0,
    PrScanBle,
    PrScanWifi,
    PrScanCount,
} PrScanMode;

typedef enum {
    PrAlertOff = 0,
    PrAlertVibro,
    PrAlertVibroSound,
    PrAlertCount,
} PrAlertMode;

typedef enum {
    PrBackendMarauder = 0, /* stock ESP32 Marauder firmware (default) */
    PrBackendPrFirmware, /* Burned companion firmware */
    PrBackendDemo, /* no hardware */
    PrBackendCount,
} PrBackend;

typedef struct {
    uint8_t uart; /* PrUartChoice */
    bool otg_5v;
    uint8_t scan_mode; /* PrScanMode */
    int8_t min_rssi; /* -100 .. -60 */
    uint8_t min_conf; /* PrConfidence Low..High */
    uint8_t alert; /* PrAlertMode */
    uint8_t alert_at; /* PrConfidence: Med or High */
    uint16_t expire_s; /* 30, 60, 120, 300 */
    bool safe_mode;
    bool csv_log; /* "Session log": one pr_<time>.csv per scan */
    bool hit_log; /* "Hit log": rolling hits.csv (100 most recent hits) */
    uint8_t backend; /* PrBackend */
    uint8_t cat_mask; /* bit (1 << PrCategory) */
} PrSettings;

#define PR_ALL_CATEGORIES_MASK ((uint8_t)(((1u << PrCatCount) - 1u) & ~1u))

extern const int8_t pr_rssi_options[5];
extern const uint16_t pr_expire_options[4];

void pr_settings_defaults(PrSettings* s);
bool pr_settings_load(Storage* storage, PrSettings* s);
bool pr_settings_save(Storage* storage, const PrSettings* s);
void pr_settings_to_filter(const PrSettings* s, PrTrackerFilter* f);
