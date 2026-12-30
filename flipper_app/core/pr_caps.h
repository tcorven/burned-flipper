/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 T. Corven
 */
/*
 * Burned — backend capability detection (see DESIGN.md §10).
 *
 * Every capability is tri-state: known-yes, known-no, or unknown, encoded as
 * two masks:   yes   = bits known to be available
 *              known = bits whose state is known (yes or no)
 * A bit in yes is always also in known.
 * Plain C99, no furi includes — host-testable.
 */
#pragma once

#include "pr_marauder.h"
#include "pr_signatures.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    PrCapMask yes;
    PrCapMask known;
} PrCaps;

typedef enum {
    PrCapStateUnknown = 0,
    PrCapStateYes,
    PrCapStateNo,
    PrCapStateOff, /* hardware could, but the user's Scan mode setting excludes it */
} PrCapState;

/* Demo backend: everything available. */
PrCaps pr_caps_demo(void);

/*
 * PR companion firmware. Before HELLO (hello == false) everything is unknown.
 * After HELLO: 'W' in caps_letters -> WIFI | WIFI_IE yes; 'B' -> BLE | BLE_ADDR |
 * BLE_FIELDS yes; RID yes if either letter; every other bit (incl. TAGS) known-no.
 */
PrCaps pr_caps_companion(bool hello, const char* caps_letters);

/*
 * Marauder. WIFI_IE and BLE_FIELDS are always known-no (Marauder doesn't print them).
 *  WIFI: yes once info->seen_banner, else unknown.
 *  RID : version >= 11800 -> yes; version known (!= 0) and lower -> no; else unknown.
 *  BLE, BLE_ADDR, TAGS: info->bt_unsupported -> no; else yes if ble_confirmed;
 *        else unknown. The worker sets ble_confirmed when any BLE message parsed,
 *        or when a sniffbt step ran >= 2 s without "Bluetooth not supported".
 */
PrCaps pr_caps_marauder(const PrMarauderInfo* info, bool ble_confirmed);

/*
 * Apply the user's Scan mode: when !want_wifi, WIFI | WIFI_IE become "off";
 * when !want_ble, BLE | BLE_ADDR | BLE_FIELDS | TAGS become "off". RID stays
 * as is (it uses both radios). Returns the mask of bits that are off.
 */
PrCapMask pr_caps_off_mask(bool want_wifi, bool want_ble);

/* State of one capability bit (exactly one bit in `cap`). */
PrCapState pr_caps_state(PrCaps caps, PrCapMask off, PrCapMask cap);

/*
 * Coverage of a category taking unknowns into account. Computes coverage with
 * the pessimistic mask (yes & ~off) and the optimistic mask ((yes | ~known) & ~off).
 * If they agree, returns that value and *uncertain = false; otherwise returns
 * the optimistic value and *uncertain = true (UI shows "?").
 */
PrCoverage pr_caps_coverage(
    const PrSignatureDb* db,
    PrCategory cat,
    PrCaps caps,
    PrCapMask off,
    bool* uncertain);

#ifdef __cplusplus
}
#endif
