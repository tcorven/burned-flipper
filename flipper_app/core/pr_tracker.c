/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 T. Corven
 */
/* Burned - matched-device tracker (see pr_tracker.h, DESIGN.md section 5). */
#include "pr_tracker.h"

#include <string.h>

static void copy_str(char* dst, size_t size, const char* src) {
    size_t n = strlen(src);
    if(n >= size) n = size - 1;
    memcpy(dst, src, n);
    dst[n] = '\0';
}

void pr_tracker_init(PrTracker* t) {
    if(!t) return;
    memset(t, 0, sizeof(*t));
    t->filter.min_rssi = -100;
    t->filter.min_confidence = PrConfLow;
    t->filter.expiry_ms = 120000;
    t->filter.category_mask = (uint8_t)((1u << PrCatCount) - 1u);
}

void pr_tracker_clear(PrTracker* t) {
    PrTrackerFilter f;
    if(!t) return;
    f = t->filter;
    memset(t, 0, sizeof(*t));
    t->filter = f;
}

static int kind_of(PrSource s) {
    switch(s) {
    case PrSrcWifiAp:
        return 1;
    case PrSrcWifiSta:
        return 2;
    default:
        return 0; /* BLE and Remote ID */
    }
}

static bool msg_source(const PrMessage* m, PrSource* out) {
    switch(m->type) {
    case PrMsgBle:
        *out = PrSrcBle;
        return true;
    case PrMsgWap:
        *out = PrSrcWifiAp;
        return true;
    case PrMsgSta:
        *out = PrSrcWifiSta;
        return true;
    case PrMsgRid:
        *out = PrSrcRemoteId;
        return true;
    default:
        return false;
    }
}

static void merge_rid(PrDevice* d, const PrMessage* m) {
    const PrRidInfo* n = &m->rid;
    d->has_rid = true;
    if(n->uas_id[0]) copy_str(d->rid.uas_id, sizeof(d->rid.uas_id), n->uas_id);
    if(n->has_location) {
        d->rid.has_location = true;
        d->rid.lat_e7 = n->lat_e7;
        d->rid.lon_e7 = n->lon_e7;
        d->rid.alt_m = n->alt_m;
    }
    if(n->has_operator) {
        d->rid.has_operator = true;
        d->rid.op_lat_e7 = n->op_lat_e7;
        d->rid.op_lon_e7 = n->op_lon_e7;
    }
    d->rid.uas_id[sizeof(d->rid.uas_id) - 1] = '\0';
}

static void apply_common(PrDevice* d, const PrMessage* m, PrSource src, uint32_t now_ms) {
    if(!m->rssi_unknown) {
        if(!d->rssi_known) {
            d->rssi_known = true;
            d->rssi_last = m->rssi;
            d->rssi_max = m->rssi;
        } else {
            d->rssi_last = m->rssi;
            if(m->rssi > d->rssi_max) d->rssi_max = m->rssi;
        }
    }
    d->last_seen_ms = now_ms;
    if(d->hits < 0xFFFF) d->hits++;
    if(src == PrSrcWifiAp || src == PrSrcWifiSta) d->channel = m->channel;
    if(m->name[0]) copy_str(d->name, sizeof(d->name), m->name);
    if(src == PrSrcRemoteId) {
        merge_rid(d, m);
        if(!d->name[0] && d->rid.uas_id[0]) copy_str(d->name, sizeof(d->name), d->rid.uas_id);
    }
}

static void set_match(PrDevice* d, const PrMatch* mt, PrSource src) {
    d->source = src;
    d->category = mt->category;
    d->confidence = mt->confidence;
    copy_str(d->label, sizeof(d->label), mt->label);
    copy_str(d->reason, sizeof(d->reason), mt->reason);
}

PrUpdateKind pr_tracker_ingest(
    PrTracker* t,
    const PrSignatureDb* db,
    const PrMessage* msg,
    uint32_t now_ms,
    PrDevice** out_dev) {
    PrSource src;
    PrMatch mt;
    PrDevice* dev = NULL;
    PrDevice* free_slot = NULL;

    if(out_dev) *out_dev = NULL;
    if(!t || !msg || !msg_source(msg, &src)) return PrUpdateNone;

    t->msgs_total++;
    if(!msg->rssi_unknown && msg->rssi < t->filter.min_rssi) return PrUpdateNone;
    if(!pr_sigdb_match(db, msg, &mt)) return PrUpdateNone;
    if(mt.confidence < t->filter.min_confidence) return PrUpdateNone;
    if(!((t->filter.category_mask >> mt.category) & 1u)) return PrUpdateNone;
    t->msgs_matched++;

    for(size_t i = 0; i < PR_MAX_DEVICES; i++) {
        PrDevice* d = &t->devices[i];
        if(!d->used) {
            if(!free_slot) free_slot = d;
            continue;
        }
        if(kind_of(d->source) == kind_of(src) && memcmp(d->mac, msg->mac, PR_MAC_LEN) == 0) {
            dev = d;
            break;
        }
    }

    if(dev) {
        PrUpdateKind kind = PrUpdateExisting;
        apply_common(dev, msg, src, now_ms);
        if(mt.confidence > dev->confidence) {
            set_match(dev, &mt, src);
            kind = PrUpdateUpgraded;
        }
        if(out_dev) *out_dev = dev;
        return kind;
    }

    if(!free_slot) {
        /* evict oldest entry whose confidence <= new one */
        uint32_t oldest_age = 0;
        for(size_t i = 0; i < PR_MAX_DEVICES; i++) {
            PrDevice* d = &t->devices[i];
            uint32_t age = now_ms - d->last_seen_ms;
            if(d->confidence > mt.confidence) continue;
            if(!free_slot || age > oldest_age) {
                free_slot = d;
                oldest_age = age;
            }
        }
        if(!free_slot) return PrUpdateNone;
    }

    dev = free_slot;
    memset(dev, 0, sizeof(*dev));
    dev->used = true;
    memcpy(dev->mac, msg->mac, PR_MAC_LEN);
    set_match(dev, &mt, src);
    dev->rssi_known = false;
    dev->rssi_last = 0;
    dev->rssi_max = 0;
    dev->first_seen_ms = now_ms;
    dev->hits = 0;
    apply_common(dev, msg, src, now_ms);
    if(out_dev) *out_dev = dev;
    return PrUpdateNew;
}

size_t pr_tracker_expire(PrTracker* t, uint32_t now_ms) {
    size_t removed = 0;
    if(!t) return 0;
    for(size_t i = 0; i < PR_MAX_DEVICES; i++) {
        PrDevice* d = &t->devices[i];
        if(d->used && (uint32_t)(now_ms - d->last_seen_ms) > t->filter.expiry_ms) {
            memset(d, 0, sizeof(*d));
            removed++;
        }
    }
    return removed;
}

size_t pr_tracker_count(const PrTracker* t, PrCategory cat) {
    size_t n = 0;
    if(!t) return 0;
    for(size_t i = 0; i < PR_MAX_DEVICES; i++) {
        const PrDevice* d = &t->devices[i];
        if(d->used && (cat == PrCatNone || d->category == cat)) n++;
    }
    return n;
}

static int rssi_key(const PrDevice* d) {
    return d->rssi_known ? d->rssi_last : -127; /* unknown RSSI sorts last */
}

static bool better(const PrDevice* a, const PrDevice* b) {
    if(a->confidence != b->confidence) return a->confidence > b->confidence;
    return rssi_key(a) > rssi_key(b);
}

size_t pr_tracker_sorted(const PrTracker* t, const PrDevice** out, size_t max) {
    size_t n = 0;
    if(!t || !out || max == 0) return 0;
    for(size_t i = 0; i < PR_MAX_DEVICES; i++) {
        const PrDevice* d = &t->devices[i];
        size_t j;
        if(!d->used) continue;
        if(n == max) {
            if(!better(d, out[n - 1])) continue; /* not in the top `max` */
            n--; /* drop the current last, then insert */
        }
        for(j = n; j > 0 && better(d, out[j - 1]); j--) out[j] = out[j - 1];
        out[j] = d;
        n++;
    }
    return n;
}

const PrDevice* pr_tracker_top(const PrTracker* t) {
    const PrDevice* top = NULL;
    if(!t) return NULL;
    for(size_t i = 0; i < PR_MAX_DEVICES; i++) {
        const PrDevice* d = &t->devices[i];
        if(d->used && (!top || better(d, top))) top = d;
    }
    return top;
}
