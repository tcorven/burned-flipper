/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 T. Corven
 */
#pragma once

#include <gui/view.h>
#include "../core/pr_types.h"
#include "../core/pr_signatures.h"
#include "../core/pr_caps.h"

typedef struct PrRadarView PrRadarView;

typedef void (*PrRadarViewOkCallback)(void* context);
typedef void (*PrRadarViewRightCallback)(void* context);

typedef enum {
    PrFooterNormal = 0,
    PrFooterNoBt, /* "No BT on ESP32: Wi-Fi only" (one-time, ~5 s) */
    PrFooterNothing, /* "Nothing to scan - see Radio status" */
} PrFooterKind;

typedef struct {
    uint8_t counts[PrCatCount]; /* indexed by PrCategory (0 unused) */
    bool has_top;
    PrCategory top_cat;
    PrConfidence top_conf;
    int8_t top_rssi;
    bool top_rssi_known; /* false: show "--" and an empty bar */
    char top_label[PR_LABEL_MAX];
    char link_text[16]; /* "ESP OK WB", "MRD v1.14", "NO ESP", "DEMO" */
    char step_text[5]; /* Marauder scan step (BLE/META/FLCK/RID/WIFI), "" otherwise */
    bool link_up;
    uint32_t msgs_total;
    uint32_t msgs_matched;
    bool safe;
    /* radio availability (computed by the scene, not in the draw callback) */
    uint8_t radio[3]; /* PrCapState for W, B, R */
    uint8_t cover[PrCatCount]; /* PrCoverage per category */
    bool uncertain[PrCatCount]; /* coverage depends on a capability that is still unknown */
    uint8_t footer; /* PrFooterKind */
} PrRadarSnapshot;

PrRadarView* pr_radar_view_alloc(void);
void pr_radar_view_free(PrRadarView* radar);
View* pr_radar_view_get_view(PrRadarView* radar);
void pr_radar_view_set_ok_callback(PrRadarView* radar, PrRadarViewOkCallback cb, void* context);
void pr_radar_view_set_right_callback(PrRadarView* radar, PrRadarViewRightCallback cb, void* context);
void pr_radar_view_set_snapshot(PrRadarView* radar, const PrRadarSnapshot* snap);
