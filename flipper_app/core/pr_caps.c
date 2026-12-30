/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 T. Corven
 */
/* Burned - backend capability detection (see pr_caps.h, DESIGN.md section 10). */
#include "pr_caps.h"

#include <string.h>

static PrCaps make_caps(PrCapMask yes, PrCapMask known) {
    PrCaps c;
    c.known = known & PR_CAP_ALL;
    c.yes = yes & c.known; /* invariant: yes is a subset of known */
    return c;
}

PrCaps pr_caps_demo(void) {
    return make_caps(PR_CAP_ALL, PR_CAP_ALL);
}

PrCaps pr_caps_companion(bool hello, const char* caps_letters) {
    PrCapMask yes = 0;
    if(!hello) return make_caps(0, 0);
    if(caps_letters) {
        if(strchr(caps_letters, 'W')) yes |= PR_CAP_WIFI | PR_CAP_WIFI_IE | PR_CAP_RID;
        if(strchr(caps_letters, 'B')) yes |= PR_CAP_BLE | PR_CAP_BLE_ADDR | PR_CAP_BLE_FIELDS | PR_CAP_RID;
    }
    return make_caps(yes, PR_CAP_ALL);
}

PrCaps pr_caps_marauder(const PrMarauderInfo* info, bool ble_confirmed) {
    const PrCapMask ble_bits = PR_CAP_BLE | PR_CAP_BLE_ADDR | PR_CAP_TAGS;
    PrCapMask yes = 0, known = PR_CAP_WIFI_IE | PR_CAP_BLE_FIELDS; /* always known-no */
    if(!info) return make_caps(yes, known);

    if(info->seen_banner) {
        yes |= PR_CAP_WIFI;
        known |= PR_CAP_WIFI;
    }
    if(info->version >= 11800) {
        yes |= PR_CAP_RID;
        known |= PR_CAP_RID;
    } else if(info->version != 0) {
        known |= PR_CAP_RID;
    }
    if(info->bt_unsupported) {
        known |= ble_bits;
    } else if(ble_confirmed) {
        yes |= ble_bits;
        known |= ble_bits;
    }
    return make_caps(yes, known);
}

PrCapMask pr_caps_off_mask(bool want_wifi, bool want_ble) {
    PrCapMask off = 0;
    if(!want_wifi) off |= PR_CAP_WIFI | PR_CAP_WIFI_IE;
    if(!want_ble) off |= PR_CAP_BLE | PR_CAP_BLE_ADDR | PR_CAP_BLE_FIELDS | PR_CAP_TAGS;
    return off;
}

PrCapState pr_caps_state(PrCaps caps, PrCapMask off, PrCapMask cap) {
    if(off & cap) return PrCapStateOff;
    if(caps.yes & cap) return PrCapStateYes;
    if(caps.known & cap) return PrCapStateNo;
    return PrCapStateUnknown;
}

PrCoverage pr_caps_coverage(
    const PrSignatureDb* db,
    PrCategory cat,
    PrCaps caps,
    PrCapMask off,
    bool* uncertain) {
    PrCapMask pess = (PrCapMask)(caps.yes & ~off);
    PrCapMask opt = (PrCapMask)((caps.yes | ~caps.known) & ~off & PR_CAP_ALL);
    PrCoverage p = pr_sigdb_coverage(db, cat, pess);
    PrCoverage o = pr_sigdb_coverage(db, cat, opt);
    if(uncertain) *uncertain = (p != o);
    return o;
}
