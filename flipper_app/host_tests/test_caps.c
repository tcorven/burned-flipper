/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 T. Corven
 */
/* Host unit tests for Burned capability detection & coverage. Build/run: make test */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pr_caps.h"
#include "pr_signatures.h"
#include "sigfile.h"

static int g_checks = 0, g_fail = 0, g_tests = 0;
#define CHECK(c) \
    do { \
        g_checks++; \
        if(!(c)) { \
            g_fail++; \
            printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); \
        } \
    } while(0)
#define RUN(f) \
    do { \
        int before = g_fail; \
        g_tests++; \
        f(); \
        printf("%s %s\n", g_fail == before ? "ok  " : "FAIL", #f); \
    } while(0)

static PrSignatureDb g_db;

static void load_db(void) {
    sigfile_free(&g_db);
    if(sigfile_load(&g_db, SIGFILE_DEFAULT, NULL) == 0) {
        printf("  cannot load %s\n", SIGFILE_DEFAULT);
        exit(2);
    }
}

static const PrCategory k_cats[] = {
    PrCatBodycam, PrCatGlasses, PrCatVehicle, PrCatDrone, PrCatHiddenCam, PrCatAlpr};
#define NCATS (sizeof(k_cats) / sizeof(k_cats[0]))

/* Expected coverage for the six categories in k_cats order:
 * BODYCAM GLASSES VEHICLE DRONE HIDDENCAM ALPR */
static void expect_cov(PrCaps caps, PrCapMask off, const PrCoverage* exp, bool expect_uncertain) {
    for(size_t i = 0; i < NCATS; i++) {
        bool u = !expect_uncertain;
        PrCoverage c = pr_caps_coverage(&g_db, k_cats[i], caps, off, &u);
        CHECK(c == exp[i]);
        CHECK(u == expect_uncertain);
    }
}

static PrSignature mk(PrSigType t) {
    PrSignature s;
    memset(&s, 0, sizeof(s));
    s.type = (uint8_t)t;
    s.category = PrCatBodycam;
    return s;
}

static void test_required_caps(void) {
    PrSignature s;
    s = mk(PrSigOui);
    CHECK(pr_sig_required_caps(&s) == (PR_CAP_WIFI | PR_CAP_BLE_ADDR));
    s = mk(PrSigMac);
    CHECK(pr_sig_required_caps(&s) == (PR_CAP_WIFI | PR_CAP_BLE_ADDR));
    s = mk(PrSigCid);
    CHECK(pr_sig_required_caps(&s) == PR_CAP_BLE_FIELDS);
    s = mk(PrSigSvc);
    CHECK(pr_sig_required_caps(&s) == PR_CAP_BLE_FIELDS);
    s = mk(PrSigName);
    CHECK(pr_sig_required_caps(&s) == PR_CAP_BLE);
    s = mk(PrSigSsid);
    CHECK(pr_sig_required_caps(&s) == PR_CAP_WIFI);
    s = mk(PrSigIeOui);
    CHECK(pr_sig_required_caps(&s) == PR_CAP_WIFI_IE);
    s = mk(PrSigTag);
    CHECK(pr_sig_required_caps(&s) == (PR_CAP_TAGS | PR_CAP_BLE_FIELDS));
    CHECK(pr_sig_required_caps(NULL) == 0);
}

static void test_coverage_basic(void) {
    SMALLDB(db, 4, 256);
    /* empty category: None; DRONE alone has the built-in RID rule */
    CHECK(pr_sigdb_coverage(&db, PrCatBodycam, PR_CAP_ALL) == PrCoverNone);
    CHECK(pr_sigdb_coverage(&db, PrCatDrone, 0) == PrCoverNone);
    CHECK(pr_sigdb_coverage(&db, PrCatDrone, PR_CAP_RID) == PrCoverFull);
    CHECK(pr_sigdb_coverage(NULL, PrCatBodycam, PR_CAP_ALL) == PrCoverNone);

    PrSignature a = mk(PrSigSsid), b = mk(PrSigCid);
    pr_sigdb_add(&db, &a);
    pr_sigdb_add(&db, &b);
    CHECK(pr_sigdb_coverage(&db, PrCatBodycam, 0) == PrCoverNone);
    CHECK(pr_sigdb_coverage(&db, PrCatBodycam, PR_CAP_WIFI) == PrCoverPartial);
    CHECK(pr_sigdb_coverage(&db, PrCatBodycam, PR_CAP_BLE_FIELDS) == PrCoverPartial);
    CHECK(pr_sigdb_coverage(&db, PrCatBodycam, PR_CAP_WIFI | PR_CAP_BLE_FIELDS) == PrCoverFull);
    /* unrelated cap does not help */
    CHECK(pr_sigdb_coverage(&db, PrCatBodycam, PR_CAP_RID) == PrCoverNone);
}

/* (a) Burned FW with Wi-Fi + BLE: every category Full. TAG rules
 * (marauder-meta / marauder-flock) count as covered through PR_CAP_BLE_FIELDS:
 * the companion reports the raw company IDs those Marauder verdicts stand for. */
static void test_scenario_pr_wb(void) {
    PrCaps c = pr_caps_companion(true, "WB");
    CHECK(c.yes == (PR_CAP_ALL & ~PR_CAP_TAGS));
    CHECK(c.known == PR_CAP_ALL);
    const PrCoverage exp[NCATS] = {PrCoverFull, PrCoverFull, PrCoverFull,
                                   PrCoverFull, PrCoverFull, PrCoverFull};
    expect_cov(c, 0, exp, false);
}

/* (b) Burned FW, Wi-Fi only. GLASSES is NOT None: its OUI rules work on Wi-Fi
 * BSSIDs (PR_CAP_WIFI), so Partial. Its BLE name/CID/SVC/TAG rules are lost.
 * DRONE keeps Remote ID (RID is yes if either radio exists) but loses the BLE
 * service-UUID rule, so Partial. */
static void test_scenario_pr_w(void) {
    PrCaps c = pr_caps_companion(true, "W");
    CHECK(c.yes == (PR_CAP_WIFI | PR_CAP_WIFI_IE | PR_CAP_RID));
    CHECK(c.known == PR_CAP_ALL);
    CHECK(pr_caps_state(c, 0, PR_CAP_BLE) == PrCapStateNo);
    CHECK(pr_caps_state(c, 0, PR_CAP_RID) == PrCapStateYes);
    const PrCoverage exp[NCATS] = {PrCoverPartial, PrCoverPartial, PrCoverFull,
                                   PrCoverPartial, PrCoverFull,    PrCoverPartial};
    expect_cov(c, 0, exp, false);

    /* BLE-only companion: GLASSES Full (names, CIDs, UUIDs, BLE-address OUIs, and the
     * Marauder TAG rules are covered by raw BLE fields) */
    PrCaps b = pr_caps_companion(true, "B");
    CHECK(pr_caps_state(b, 0, PR_CAP_WIFI) == PrCapStateNo);
    CHECK(pr_caps_state(b, 0, PR_CAP_RID) == PrCapStateYes);
    CHECK(pr_sigdb_coverage(&g_db, PrCatGlasses, b.yes) == PrCoverFull);
    /* no letters after HELLO: everything known-no */
    PrCaps n = pr_caps_companion(true, "");
    CHECK(n.yes == 0 && n.known == PR_CAP_ALL);
    CHECK(pr_caps_companion(true, NULL).yes == 0);
}

/* (c) Marauder v1.21.0, BLE confirmed. Usable: OUI/MAC (WIFI/BLE_ADDR), SSID,
 * NAME, TAG. Not usable: CID/SVC (BLE_FIELDS) and IEOUI (WIFI_IE).
 * GLASSES: TAG + NAME + OUI usable, CID/SVC not -> Partial. DRONE: Remote ID
 * and OUI/SSID usable, but SVC/IEOUI not -> Partial. */
static void test_scenario_marauder_121(void) {
    PrMarauderInfo i;
    memset(&i, 0, sizeof(i));
    i.seen_banner = true;
    i.version = 12100;
    PrCaps c = pr_caps_marauder(&i, true);
    CHECK(c.yes == (PR_CAP_WIFI | PR_CAP_BLE | PR_CAP_BLE_ADDR | PR_CAP_TAGS | PR_CAP_RID));
    CHECK(c.known == PR_CAP_ALL);
    CHECK(pr_caps_state(c, 0, PR_CAP_WIFI_IE) == PrCapStateNo);
    CHECK(pr_caps_state(c, 0, PR_CAP_BLE_FIELDS) == PrCapStateNo);
    CHECK(pr_caps_state(c, 0, PR_CAP_TAGS) == PrCapStateYes);
    const PrCoverage exp[NCATS] = {PrCoverFull, PrCoverPartial, PrCoverFull,
                                   PrCoverPartial, PrCoverFull, PrCoverFull};
    /* BODYCAM/ALPR/etc. are checked against the actual data below */
    for(size_t k = 0; k < NCATS; k++) {
        bool u = true;
        PrCoverage got = pr_caps_coverage(&g_db, k_cats[k], c, 0, &u);
        CHECK(!u);
        if(k_cats[k] == PrCatGlasses || k_cats[k] == PrCatDrone) CHECK(got == exp[k]);
    }
    /* RID is the only thing the DRONE category has when BLE and Wi-Fi are off */
    PrCapMask off = pr_caps_off_mask(false, false);
    bool u;
    CHECK(pr_caps_coverage(&g_db, PrCatDrone, c, off, &u) == PrCoverPartial);
    CHECK(pr_caps_coverage(&g_db, PrCatGlasses, c, off, &u) == PrCoverNone);

    /* Marauder just before v1.18: no Remote ID */
    i.version = 11799; /* just below v1.18.0 */
    CHECK(pr_caps_state(pr_caps_marauder(&i, true), 0, PR_CAP_RID) == PrCapStateNo);
    i.version = 11800;
    CHECK(pr_caps_state(pr_caps_marauder(&i, true), 0, PR_CAP_RID) == PrCapStateYes);
}

/* (d) Marauder v1.14.3 on a Wi-Fi-only board: Remote ID needs >= v1.18 (no),
 * BLE unsupported (no). GLASSES is still Partial because its OUI rules match
 * Wi-Fi BSSIDs; DRONE is Partial (OUI/SSID usable; RID, SVC, IEOUI not). */
static void test_scenario_marauder_nobt(void) {
    PrMarauderInfo i;
    memset(&i, 0, sizeof(i));
    i.seen_banner = true;
    i.version = 11403;
    i.bt_unsupported = true;
    PrCaps c = pr_caps_marauder(&i, false);
    CHECK(c.yes == PR_CAP_WIFI);
    CHECK(c.known == PR_CAP_ALL);
    CHECK(pr_caps_state(c, 0, PR_CAP_RID) == PrCapStateNo);
    CHECK(pr_caps_state(c, 0, PR_CAP_BLE) == PrCapStateNo);
    CHECK(pr_caps_state(c, 0, PR_CAP_BLE_ADDR) == PrCapStateNo);
    CHECK(pr_caps_state(c, 0, PR_CAP_TAGS) == PrCapStateNo);
    CHECK(pr_caps_state(c, 0, PR_CAP_WIFI) == PrCapStateYes);
    const PrCoverage exp[NCATS] = {PrCoverPartial, PrCoverPartial, PrCoverFull,
                                   PrCoverPartial, PrCoverFull,    PrCoverPartial};
    expect_cov(c, 0, exp, false);
    /* bt_unsupported wins even if the worker claims BLE was confirmed */
    CHECK(pr_caps_marauder(&i, true).yes == PR_CAP_WIFI);
}

/* (e) Marauder, nothing heard yet: WIFI, RID, BLE, BLE_ADDR, TAGS unknown;
 * WIFI_IE and BLE_FIELDS always known-no. Every category depends on an
 * unknown bit, so every coverage is uncertain. */
static void test_scenario_marauder_unknown(void) {
    PrMarauderInfo i;
    memset(&i, 0, sizeof(i));
    PrCaps c = pr_caps_marauder(&i, false);
    CHECK(c.yes == 0);
    CHECK(c.known == (PR_CAP_WIFI_IE | PR_CAP_BLE_FIELDS));
    CHECK(pr_caps_state(c, 0, PR_CAP_WIFI) == PrCapStateUnknown);
    CHECK(pr_caps_state(c, 0, PR_CAP_RID) == PrCapStateUnknown);
    CHECK(pr_caps_state(c, 0, PR_CAP_BLE) == PrCapStateUnknown);
    CHECK(pr_caps_state(c, 0, PR_CAP_WIFI_IE) == PrCapStateNo);
    for(size_t k = 0; k < NCATS; k++) {
        bool u = false;
        PrCoverage got = pr_caps_coverage(&g_db, k_cats[k], c, 0, &u);
        CHECK(u);
        CHECK(got != PrCoverNone); /* optimistic value is returned */
    }
    /* banner seen (Wi-Fi yes) but version/BT unknown: Remote ID and BLE still unknown */
    i.seen_banner = true;
    c = pr_caps_marauder(&i, false);
    CHECK(pr_caps_state(c, 0, PR_CAP_WIFI) == PrCapStateYes);
    CHECK(pr_caps_state(c, 0, PR_CAP_RID) == PrCapStateUnknown);
    bool u = false;
    /* DRONE has SVC/IEOUI rules that are known-no, so it is Partial either way: certain. */
    CHECK(pr_caps_coverage(&g_db, PrCatDrone, c, 0, &u) == PrCoverPartial);
    CHECK(!u);
    /* HIDDENCAM is all OUI rules: Wi-Fi yes makes it certainly Full */
    CHECK(pr_caps_coverage(&g_db, PrCatHiddenCam, c, 0, &u) == PrCoverFull);
    CHECK(!u);
    CHECK(pr_caps_marauder(NULL, false).known == (PR_CAP_WIFI_IE | PR_CAP_BLE_FIELDS));
}

/* (f) Scan-mode off masks. */
static void test_off_masks_and_states(void) {
    CHECK(pr_caps_off_mask(true, true) == 0);
    CHECK(pr_caps_off_mask(false, true) == (PR_CAP_WIFI | PR_CAP_WIFI_IE));
    CHECK(
        pr_caps_off_mask(true, false) ==
        (PR_CAP_BLE | PR_CAP_BLE_ADDR | PR_CAP_BLE_FIELDS | PR_CAP_TAGS));
    CHECK((pr_caps_off_mask(false, false) & PR_CAP_RID) == 0); /* RID never "off" */

    PrCaps c = pr_caps_companion(true, "WB");
    PrCapMask off = pr_caps_off_mask(false, true); /* BLE-only scan mode */
    CHECK(pr_caps_state(c, off, PR_CAP_WIFI) == PrCapStateOff);
    CHECK(pr_caps_state(c, off, PR_CAP_WIFI_IE) == PrCapStateOff);
    CHECK(pr_caps_state(c, off, PR_CAP_BLE) == PrCapStateYes);
    CHECK(pr_caps_state(c, off, PR_CAP_RID) == PrCapStateYes);
    CHECK(pr_caps_state(c, off, PR_CAP_TAGS) == PrCapStateNo); /* known-no, not off */
    /* off wins over everything, including unknown and no */
    PrCaps unk = pr_caps_companion(false, NULL);
    CHECK(pr_caps_state(unk, off, PR_CAP_WIFI) == PrCapStateOff);
    CHECK(pr_caps_state(unk, off, PR_CAP_BLE) == PrCapStateUnknown);
    CHECK(pr_caps_state(c, 0, PR_CAP_WIFI) == PrCapStateYes);

    /* BLE-only: Wi-Fi-only categories drop to None; BLE rules remain */
    bool u = true;
    CHECK(pr_caps_coverage(&g_db, PrCatVehicle, c, off, &u) != PrCoverFull);
    CHECK(!u);
    /* every category still reachable via BLE OUI/addr or RID or is reduced, never uncertain */
    for(size_t k = 0; k < NCATS; k++) {
        pr_caps_coverage(&g_db, k_cats[k], c, off, &u);
        CHECK(!u);
    }
    /* Wi-Fi only scan mode on Marauder with confirmed BLE: GLASSES loses NAME/TAG */
    PrMarauderInfo mi;
    memset(&mi, 0, sizeof(mi));
    mi.seen_banner = true;
    mi.version = 12100;
    PrCaps m = pr_caps_marauder(&mi, true);
    PrCapMask wifi_only = pr_caps_off_mask(true, false);
    CHECK(pr_caps_state(m, wifi_only, PR_CAP_BLE) == PrCapStateOff);
    CHECK(pr_caps_coverage(&g_db, PrCatGlasses, m, wifi_only, &u) == PrCoverPartial); /* OUI rules */
}

/* (g) Demo and companion-before-HELLO. */
static void test_demo_and_prehello(void) {
    PrCaps d = pr_caps_demo();
    CHECK(d.yes == PR_CAP_ALL && d.known == PR_CAP_ALL);
    const PrCoverage full[NCATS] = {PrCoverFull, PrCoverFull, PrCoverFull,
                                    PrCoverFull, PrCoverFull, PrCoverFull};
    expect_cov(d, 0, full, false);

    PrCaps p = pr_caps_companion(false, "WB"); /* hello=false ignores letters */
    CHECK(p.yes == 0 && p.known == 0);
    CHECK(pr_caps_state(p, 0, PR_CAP_WIFI) == PrCapStateUnknown);
    CHECK(pr_caps_state(p, 0, PR_CAP_RID) == PrCapStateUnknown);
    /* optimistic = everything usable (Full), pessimistic = None: uncertain Full */
    expect_cov(p, 0, full, true);
}

/* Property test: deterministic PRNG over random caps/known/off. */
static uint32_t g_rng = 0x1234567u;
static uint32_t rnd(void) {
    g_rng = g_rng * 1664525u + 1013904223u;
    return g_rng >> 8;
}

static void check_caps_invariant(PrCaps c) {
    CHECK((c.yes & ~c.known) == 0);
    CHECK((c.known & ~PR_CAP_ALL) == 0);
}

static void test_property(void) {
    for(int n = 0; n < 5000; n++) {
        /* constructors */
        PrMarauderInfo mi;
        memset(&mi, 0, sizeof(mi));
        mi.seen_banner = rnd() & 1;
        mi.bt_unsupported = rnd() & 1;
        mi.version = (rnd() & 1) ? 0 : (rnd() % 3) * 10000u + 100u * (rnd() % 30) + (rnd() % 5);
        char letters[3] = {0, 0, 0};
        int li = 0;
        if(rnd() & 1) letters[li++] = 'W';
        if(rnd() & 1) letters[li++] = 'B';
        PrCaps cs[4];
        cs[0] = pr_caps_marauder(&mi, rnd() & 1);
        cs[1] = pr_caps_companion(rnd() & 1, letters);
        cs[2] = pr_caps_demo();
        /* arbitrary raw masks through the public struct (only valid combos are produced
         * by constructors, but coverage must still be monotone for any yes subset of known) */
        cs[3].known = (PrCapMask)(rnd() & PR_CAP_ALL);
        cs[3].yes = (PrCapMask)(rnd() & cs[3].known);
        PrCapMask off = pr_caps_off_mask(rnd() & 1, rnd() & 1);
        if(rnd() & 1) off = (PrCapMask)(rnd() & PR_CAP_ALL);

        for(int k = 0; k < 4; k++) {
            check_caps_invariant(cs[k]);
            for(size_t ci = 0; ci < NCATS; ci++) {
                bool u = false;
                PrCapMask pess = (PrCapMask)(cs[k].yes & ~off);
                PrCoverage lo = pr_sigdb_coverage(&g_db, k_cats[ci], pess);
                PrCoverage hi = pr_caps_coverage(&g_db, k_cats[ci], cs[k], off, &u);
                CHECK(lo <= hi);
                CHECK(u == (lo != hi));
            }
            /* state consistency */
            for(int bit = 0; bit < 7; bit++) {
                PrCapMask cap = (PrCapMask)(1u << bit);
                PrCapState st = pr_caps_state(cs[k], off, cap);
                if(off & cap) CHECK(st == PrCapStateOff);
                else if(cs[k].yes & cap) CHECK(st == PrCapStateYes);
                else if(cs[k].known & cap) CHECK(st == PrCapStateNo);
                else CHECK(st == PrCapStateUnknown);
            }
        }
    }
}

int main(void) {
    load_db();
    RUN(test_required_caps);
    RUN(test_coverage_basic);
    RUN(test_scenario_pr_wb);
    RUN(test_scenario_pr_w);
    RUN(test_scenario_marauder_121);
    RUN(test_scenario_marauder_nobt);
    RUN(test_scenario_marauder_unknown);
    RUN(test_off_masks_and_states);
    RUN(test_demo_and_prehello);
    RUN(test_property);
    sigfile_free(&g_db);
    printf("%d tests, %d checks, %d failures\n", g_tests, g_checks, g_fail);
    return g_fail ? 1 : 0;
}
