/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 T. Corven
 */
/*
 * Burned — table of matched devices (see DESIGN.md §5).
 * Not thread-safe: the app guards it with a FuriMutex.
 */
#pragma once

#include "pr_signatures.h"
#include "pr_types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    bool used;
    uint8_t mac[PR_MAC_LEN];
    PrSource source;
    PrCategory category;
    PrConfidence confidence;
    char label[PR_LABEL_MAX];
    char reason[PR_REASON_MAX];
    char name[PR_NAME_MAX]; /* BLE name / SSID / UAS ID */
    bool rssi_known; /* false until a message with a real RSSI arrives (UI shows "--") */
    int8_t rssi_last;
    int8_t rssi_max;
    uint8_t channel; /* Wi-Fi only */
    uint32_t first_seen_ms;
    uint32_t last_seen_ms;
    uint16_t hits;
    bool has_rid;
    PrRidInfo rid;
    bool alerted; /* UI sets this once it has alerted for the device */
} PrDevice;

typedef struct {
    int8_t min_rssi; /* ignore observations weaker than this (dBm) */
    PrConfidence min_confidence; /* ignore matches below this */
    uint32_t expiry_ms; /* drop devices not seen for this long */
    uint8_t category_mask; /* bit (1 << PrCategory) set = category enabled */
} PrTrackerFilter;

typedef struct {
    PrDevice devices[PR_MAX_DEVICES];
    PrTrackerFilter filter;
    uint32_t msgs_total; /* BLE/WAP/STA/RID messages ingested */
    uint32_t msgs_matched; /* of which matched a signature and passed filters */
} PrTracker;

typedef enum {
    PrUpdateNone = 0, /* no match / filtered out */
    PrUpdateExisting, /* known device refreshed */
    PrUpdateNew, /* device added */
    PrUpdateUpgraded, /* known device, but category/confidence went up */
} PrUpdateKind;

/* Defaults: min_rssi -100, min_confidence Low, expiry 120 s, all categories. */
void pr_tracker_init(PrTracker* t);
void pr_tracker_clear(PrTracker* t); /* devices + counters, keeps filter */

/*
 * Match `msg` against `db`; if it matches and passes the filter, insert or
 * update the device keyed by (mac, source-kind) — RID and BLE from the same
 * MAC are the same device; Wi-Fi AP and STA are distinct.
 * When full, evicts the entry with the oldest last_seen among those with
 * confidence <= the new one; if none qualifies the message is dropped.
 * *out_dev (optional) receives the device pointer for New/Existing/Upgraded.
 */
PrUpdateKind pr_tracker_ingest(
    PrTracker* t,
    const PrSignatureDb* db,
    const PrMessage* msg,
    uint32_t now_ms,
    PrDevice** out_dev);

/* Remove devices whose last_seen is older than filter.expiry_ms. Returns removed count. */
size_t pr_tracker_expire(PrTracker* t, uint32_t now_ms);

/* Active device count for a category (PrCatNone = all). */
size_t pr_tracker_count(const PrTracker* t, PrCategory cat);

/*
 * Fill `out` with pointers to active devices sorted by confidence desc,
 * then rssi_last desc. Returns number written (<= max).
 */
size_t pr_tracker_sorted(const PrTracker* t, const PrDevice** out, size_t max);

/* Highest confidence, then strongest rssi_last. NULL if empty. */
const PrDevice* pr_tracker_top(const PrTracker* t);

#ifdef __cplusplus
}
#endif
