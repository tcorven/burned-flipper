/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 T. Corven
 */
/*
 * Burned — ESP32 Marauder backend (see DESIGN.md §9).
 *
 * Lets the app run on stock ESP32 Marauder firmware (tested formats: v1.14.3
 * … v1.21.0) instead of the Burned companion firmware. Two pure pieces:
 *
 *  1. PrMarauderParser: turns Marauder's human-readable serial output into the
 *     same PrMessage structs the companion protocol produces.
 *  2. PrMarauderSched: a time-driven cycle over Marauder's *listening* commands
 *     (an allowlist — nothing that transmits attacks is ever sent):
 *        info · stopscan · sniffbt · sniffbt -t meta · sniffbt -t flock ·
 *        remoteid scan (v1.18+) · scanall
 *
 * Plain C99, no furi includes — host-testable.
 */
#pragma once

#include "pr_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Tags put in PrMessage.tag (matched by TAG signatures). */
#define PR_TAG_MARAUDER_META  "marauder-meta"
#define PR_TAG_MARAUDER_FLOCK "marauder-flock"

/* Scheduler steps, in cycle order. */
typedef enum {
    PrMrdStepNone = 0,
    PrMrdStepBle, /* "sniffbt"            general BLE: "<rssi> Device: <name|mac>" */
    PrMrdStepMeta, /* "sniffbt -t meta"    Marauder's Meta/Luxottica ID filter */
    PrMrdStepFlock, /* "sniffbt -t flock"   Marauder's Flock Penguin filter */
    PrMrdStepRid, /* "remoteid scan"      ASTM F3411 Remote ID, Marauder >= v1.18.0 */
    PrMrdStepWifi, /* "scanall"            Wi-Fi APs + client stations */
    PrMrdStepCount,
} PrMrdStep;

/* What the parser learned from `info` and error lines. */
typedef struct {
    bool seen_banner; /* "Firmware: Marauder" or "Version: v…" seen */
    uint32_t version; /* major*10000 + minor*100 + patch, 0 = unknown. v1.18.0 -> 11800 */
    char version_str[12]; /* "v1.14.3" */
    char hardware[24]; /* "Hardware: ..." value, truncated */
    bool bt_unsupported; /* saw "Bluetooth not supported" */
} PrMarauderInfo;

typedef struct {
    PrMarauderInfo info;
    /* Flock output is 3 lines ("<rssi> <MAC>", " Name: x", " Serial: y").
     * The first line is emitted at once (tag marauder-flock); " Name:" emits the
     * same MAC again with the name; " Serial:" emits only if no name was seen.
     * Any other line clears this state and is parsed normally. */
    bool flock_pending;
    PrMessage flock_msg;
} PrMarauderParser;

typedef enum {
    PrMrdLineNone = 0, /* ignored (prompt, echo, status chatter, unknown) */
    PrMrdLineInfo, /* updated parser->info (banner / version / hardware / BT unsupported) */
    PrMrdLineMessage, /* *out filled with a BLE / WAP / STA / RID PrMessage */
} PrMrdLineResult;

void pr_marauder_parser_init(PrMarauderParser* p);

/*
 * Parse one line (no CR/LF). `step` is the scheduler step whose command was
 * last sent — used only where the format alone is ambiguous. Formats handled
 * (verified against Marauder source v1.14.3 and v1.21.0):
 *
 *   "Firmware: Marauder" | "Version: v1.14.3" | "Hardware: <x>" | "Bluetooth not supported"
 *   BLE   "<rssi> Device: <name or aa:bb:cc:dd:ee:ff>"
 *         -> PrMsgBle; if the value is a MAC use it, else name = value and
 *            mac = pr_marauder_pseudo_mac(value).  addr_random = false.
 *   META  "Meta Device: <rssi> <name or mac>"  (any amount of spaces)
 *         -> PrMsgBle with tag "marauder-meta"
 *   FLOCK "<rssi> <AA:BB:CC:DD:EE:FF>" then " Name: <n>" then " Serial: <s|N/A>"
 *         -> PrMsgBle with tag "marauder-flock" on the first line; again with
 *            name = n on " Name:"; with name = serial on " Serial:" if no name.
 *   AP    "<rssi> Ch: <ch> <bssid> ESSID: <ssid>[ <HH HH>]"
 *         (scanall appends the 2 beacon-interval bytes as hex, and for hidden
 *          networks prints the BSSID as the ESSID; both are stripped -> "")
 *         -> PrMsgWap
 *   STA   "<n>: sta: <sta> -> ap: <ap>"  or  "<n>: ap: <ap> -> sta: <sta>"
 *         -> PrMsgSta, rssi_unknown = true, bssid = ap
 *   RID   "RID,<ms>,<uasid|mac>,<opid>,<mask>,<ch>,<rssi>,<pkts>,<rate>,<active|lost>,
 *          <lost#>,<reacq#>,<lastlost>,<lastreacq>,<lat>,<lon>,<alt>,<altvalid>,
 *          <h>,<hvalid>,<spd>,<svalid>,<dir>,<dvalid>,<oplat>,<oplon>[,auth...]"
 *         lat/lon are decimal degrees with up to 7 decimals -> *_e7 by integer math.
 *         0/0 = no location. alt used only if altvalid == 1. "lost" lines are ignored.
 *         transport from mask: bit0 beacon 'W', bit1 NAN 'N', bit2/3 BLE 'B'.
 *         mac = the field if it parses as a MAC, else pseudo_mac(uasid); uas_id = field.
 *         -> PrMsgRid
 * A leading "> " / "# " prompt or echo is ignored. Never crashes on garbage.
 */
PrMrdLineResult pr_marauder_parse_line(
    PrMarauderParser* p,
    const char* line,
    PrMrdStep step,
    PrMessage* out);

/* Locally administered, unicast pseudo-MAC from a string (FNV-1a 64-bit):
 * mac[0] = (h0 & 0xFC) | 0x02. Deterministic. OUI rules never match it. */
void pr_marauder_pseudo_mac(const char* s, uint8_t mac[PR_MAC_LEN]);

/* "v1.18.0" / "1.18" / "v1.14.3-dev" -> 11800 / 11800 / 11403 ; 0 if unparsable. */
uint32_t pr_marauder_parse_version(const char* s);

/* ---------------------------------------------------------------------- */

typedef struct {
    bool want_ble; /* user scan mode includes BLE */
    bool want_wifi; /* user scan mode includes Wi-Fi */
    uint32_t dwell_ms[PrMrdStepCount]; /* per-step duration; 0 = skip step */
    uint32_t settle_ms; /* gap after "stopscan" before the next command (default 700) */
    uint32_t info_timeout_ms; /* wait for the `info` banner (default 2500) */
} PrMarauderSchedConfig;

typedef enum {
    PrMrdPhaseInit = 0, /* nothing sent yet */
    PrMrdPhaseInfo, /* sent "stopscan" + "info", waiting for banner or timeout */
    PrMrdPhaseSettle, /* sent "stopscan", waiting settle_ms */
    PrMrdPhaseRun, /* step command sent, dwelling */
    PrMrdPhaseStopped,
} PrMrdPhase;

typedef struct {
    PrMarauderSchedConfig cfg;
    PrMrdPhase phase;
    PrMrdStep step; /* current / next step */
    uint32_t phase_start_ms;
    uint32_t cycles; /* completed full cycles */
} PrMarauderSched;

/* Defaults: BLE 8000, META 6000, FLOCK 4000, RID 8000, WIFI 10000 ms; settle 700; info 2500. */
void pr_marauder_sched_default_config(PrMarauderSchedConfig* cfg, bool want_ble, bool want_wifi);
void pr_marauder_sched_init(PrMarauderSched* s, const PrMarauderSchedConfig* cfg);

/*
 * Advance the schedule. Writes at most ONE command line (with trailing "\n")
 * into `cmd` and returns its length (0 = nothing to send now). Call every
 * ~50 ms. Step eligibility is decided from `info` each time a step starts:
 *   BLE/META/FLOCK need want_ble && !info->bt_unsupported;
 *   RID needs info->version >= 11800 (or version unknown = skip) — and runs if
 *       want_ble || want_wifi (it uses both radios);
 *   WIFI needs want_wifi.
 * If no step is eligible, the scheduler idles in Settle (re-checking each period).
 * Sequence per step: "stopscan\n" -> settle -> "<step command>\n" -> dwell -> next.
 * The very first call sends "stopscan\n", then "info\n" on the following call.
 */
size_t pr_marauder_sched_tick(
    PrMarauderSched* s,
    const PrMarauderInfo* info,
    uint32_t now_ms,
    char* cmd,
    size_t cmd_size);

/* Returns "stopscan\n" length into cmd and moves to Stopped. Call on app exit. */
size_t pr_marauder_sched_stop(PrMarauderSched* s, char* cmd, size_t cmd_size);

/* Command text (no newline) for a step, e.g. "sniffbt -t meta". "" for None. */
const char* pr_marauder_step_command(PrMrdStep step);
/* Short UI label, 4 chars: "BLE ", "META", "FLCK", "RID ", "WIFI", "----". */
const char* pr_marauder_step_label(PrMrdStep step);

#ifdef __cplusplus
}
#endif
