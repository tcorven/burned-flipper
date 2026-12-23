/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 T. Corven
 */
/*
 * Burned — rolling hit log, pure formatting part (see DESIGN.md §11).
 *
 * The app keeps SD:/apps_data/burned/hits.csv holding the most recent
 * PR_HITLOG_MAX hits (oldest first). A "hit" = a device newly detected or
 * upgraded (PrUpdateNew / PrUpdateUpgraded) — not every repeat observation.
 * File I/O lives in helpers/pr_hitlog.c; this header is plain C99, host-testable.
 */
#pragma once

#include "pr_tracker.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PR_HITLOG_MAX     100 /* rows kept in hits.csv */
#define PR_HITLOG_ROW_MAX 320 /* longest formatted row incl. '\n' and NUL */

/* Header line (no newline). Columns, in order:
 * time,event,category,confidence,label,reason,source,mac,name,rssi,channel,lat,lon,backend */
extern const char pr_hitlog_header[];

typedef struct {
    char time[20]; /* "2026-11-24 21:58:03" (Flipper RTC, local time) */
    const char* event; /* "NEW" or "UPGRADE" */
    const char* backend; /* "Marauder", "Burned FW" or "Demo" */
    bool safe_mode; /* redact MAC (last 3 octets -> xx) and drop lat/lon */
} PrHitMeta;

/*
 * Format one CSV row (RFC 4180) ending in '\n' into buf. Returns length
 * excluding NUL, or 0 if it does not fit (buf left NUL-terminated).
 *  - category = pr_category_name(), confidence = pr_confidence_token(),
 *    source = "BLE" | "WiFi AP" | "WiFi client" | "Remote ID"
 *  - mac "AA:BB:CC:DD:EE:FF" ("AA:BB:CC:xx:xx:xx" in safe mode)
 *  - rssi empty if !rssi_known ; channel empty if 0 ; lat/lon decimal degrees
 *    with 7 decimals from *_e7 by integer math (e.g. "-74.0060000"), empty if
 *    !has_rid || !rid.has_location || safe_mode
 *  - TEXT fields (label, reason, name, backend, event, time) are quoted when they
 *    contain ',', '"', CR or LF ('"' doubled), and — to stop spreadsheet formula
 *    injection from attacker-chosen SSIDs/BLE names — prefixed with a single
 *    quote (') when they start with '=', '+', '-', '@', TAB or CR.
 *    Numeric fields (rssi, channel, lat, lon) are never prefixed.
 */
size_t pr_hitlog_format_row(
    char* buf,
    size_t size,
    const PrHitMeta* meta,
    const PrDevice* dev);

/* Append one escaped TEXT field (rules above) at buf[pos]; returns new pos, or
 * `size` (overflow marker) if it does not fit. Exposed for tests. */
size_t pr_csv_put_text(char* buf, size_t size, size_t pos, const char* s);

/* How many of the oldest existing rows must be dropped so that
 * existing + pending <= PR_HITLOG_MAX. (pending > MAX: also drop all existing
 * rows; the caller then writes only the newest MAX pending rows.) */
uint32_t pr_hitlog_rows_to_drop(uint32_t existing_rows, uint32_t pending_rows);

#ifdef __cplusplus
}
#endif
