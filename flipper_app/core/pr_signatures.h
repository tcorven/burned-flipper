/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 T. Corven
 */
/*
 * Burned — signature database (see DESIGN.md §4).
 *
 * Signatures are text lines so students can read and edit them on the SD card:
 *
 *   CATEGORY|CONFIDENCE|TYPE|VALUE|LABEL
 *   BODYCAM|HIGH|OUI|00:25:DF|Axon bodycam/Taser
 *   GLASSES|HIGH|CID|0x0D53|Luxottica (Ray-Ban Meta)
 *   HIDDENCAM|LOW|SSID|ipcam|"ipcam" SSID
 *
 * CATEGORY  : BODYCAM GLASSES VEHICLE DRONE HIDDENCAM ALPR
 * CONFIDENCE: LOW MED HIGH
 * TYPE      : OUI MAC CID SVC NAME SSID IEOUI TAG
 *             TAG = exact, case-insensitive match on a verdict the scanner backend
 *             made itself, e.g.  GLASSES|MED|TAG|marauder-meta|Meta device (Marauder)
 * VALUE     : OUI/IEOUI "AA:BB:CC" ; MAC "AA:BB:CC:DD:EE:FF" ;
 *             CID/SVC hex "0x01AB" or "01AB" ; NAME/SSID substring (case-insensitive)
 * Blank lines and lines starting with '#' are ignored. Whitespace around fields is trimmed.
 *
 * The shipped defaults are the same text format, as an asset file
 * (files/signatures_default.txt); the app copies it to the SD data folder.
 *
 * Storage is compact: a PrSignatureDb holds 12-byte PrSigEntry records plus a string pool
 * (labels and NAME/SSID/TAG patterns are interned, MAC bytes are stored raw). PrSignature is
 * the expanded form used for parsing, formatting and pr_sigdb_get().
 */
#pragma once

#include "pr_types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint8_t type; /* PrSigType */
    uint8_t category; /* PrCategory */
    uint8_t confidence; /* PrConfidence */
    uint32_t value; /* OUI / IEOUI (0xAABBCC), CID, SVC */
    uint8_t mac[PR_MAC_LEN]; /* PrSigMac only */
    char pattern[PR_PATTERN_MAX]; /* NAME / SSID, lowercase */
    char label[PR_LABEL_MAX];
} PrSignature;

#define PR_SIG_NO_DATA 0xFFFFu /* PrSigEntry.data_off when unused */

/* Compact stored form. label_off / data_off are byte offsets into the db string pool.
 * data_off: NUL-terminated lowercase pattern (NAME/SSID/TAG), 6 raw MAC bytes (MAC),
 * or PR_SIG_NO_DATA. value = OUI / IEOUI / CID / SVC. */
typedef struct {
    uint8_t type; /* PrSigType */
    uint8_t category; /* PrCategory */
    uint8_t confidence; /* PrConfidence */
    uint8_t reserved;
    uint16_t label_off;
    uint16_t data_off;
    uint32_t value;
} PrSigEntry;

#ifdef __cplusplus
static_assert(sizeof(PrSigEntry) == 12, "PrSigEntry must be 12 bytes");
#else
_Static_assert(sizeof(PrSigEntry) == 12, "PrSigEntry must be 12 bytes");
#endif

typedef struct {
    PrSigEntry* items; /* caller-provided storage */
    size_t count;
    size_t capacity;
    char* pool; /* caller-provided string pool */
    size_t pool_used;
    size_t pool_capacity;
} PrSignatureDb;

typedef struct {
    PrCategory category;
    PrConfidence confidence;
    int32_t sig_index; /* index into the db; -1 for built-in rules (Remote ID) */
    char label[PR_LABEL_MAX];
    char reason[PR_REASON_MAX]; /* e.g. "OUI 00:25:DF", "BLE company ID 0x0D53" */
} PrMatch;

void pr_sigdb_init(
    PrSignatureDb* db,
    PrSigEntry* items,
    size_t capacity,
    char* pool,
    size_t pool_capacity);
void pr_sigdb_clear(PrSignatureDb* db);

/* Parse one text line. Returns false for comments, blanks and malformed lines. */
bool pr_sigdb_parse_line(const char* line, PrSignature* out);

/* Inverse of parse (no trailing newline). Returns length or 0 if too small. */
size_t pr_sigdb_format_line(const PrSignature* sig, char* buf, size_t size);

/* Worst-case pool bytes `sig` needs (no dedupe): label + NUL, plus pattern + NUL or 6 MAC bytes. */
size_t pr_sig_pool_bytes(const PrSignature* sig);

/*
 * Intern strings and append an entry. Returns false (db unchanged) when the item table or
 * the pool is full, or when a pool offset would not fit in 16 bits (> 0xFFFE).
 */
bool pr_sigdb_add(PrSignatureDb* db, const PrSignature* sig);

/* Expand entry `i` into `out`. Returns false if i is out of range or the entry is corrupt. */
bool pr_sigdb_get(const PrSignatureDb* db, size_t i, PrSignature* out);

/* Number of signatures of a category (PrCatNone = all). */
size_t pr_sigdb_count(const PrSignatureDb* db, PrCategory cat);

/*
 * Classify a BLE / WAP / STA / RID message. Picks the highest-confidence match;
 * on a tie the first matching signature wins. Rules:
 *  - RID messages always match: DRONE / HIGH, reason "Remote ID (BLE|WiFi|NAN)".
 *  - OUI rules are skipped when the address is locally administered
 *    (first byte & 0x02) or, for BLE, when addr_random is true.
 *  - BLE: CID, SVC, NAME, OUI, MAC.   WAP: OUI, MAC, SSID, IEOUI.   STA: OUI, MAC.
 *  - TAG rules apply to every message type whose tag is non-empty.
 *    Reason string: "Marauder filter 'meta'" for tags "marauder-<x>", else "Tag '<tag>'".
 * Returns false if nothing matched (best->category = PrCatNone).
 */
bool pr_sigdb_match(const PrSignatureDb* db, const PrMessage* msg, PrMatch* best);

/*
 * ---- Capabilities & coverage (DESIGN.md §10) ----
 * What the active backend can observe. A signature is usable only if the
 * backend reports the fields it needs; a category's coverage is derived from
 * how many of its loaded signatures are usable.
 */
typedef uint16_t PrCapMask;
#define PR_CAP_WIFI       (1u << 0) /* Wi-Fi APs/stations: BSSID/MAC + SSID */
#define PR_CAP_WIFI_IE    (1u << 1) /* beacon vendor-IE OUIs (Burned FW only) */
#define PR_CAP_BLE        (1u << 2) /* BLE adverts at all (names) */
#define PR_CAP_BLE_ADDR   (1u << 3) /* BLE addresses usable for OUI/MAC rules */
#define PR_CAP_BLE_FIELDS (1u << 4) /* BLE company IDs + service UUIDs (Burned FW only) */
#define PR_CAP_RID        (1u << 5) /* decoded ASTM F3411 Remote ID */
#define PR_CAP_TAGS       (1u << 6) /* backend verdict tags (Marauder meta/flock filters) */
#define PR_CAP_ALL        ((PrCapMask)0x7F)

typedef enum {
    PrCoverNone = 0, /* no loaded rule of this category can match with these caps */
    PrCoverPartial, /* some rules can */
    PrCoverFull, /* every rule can */
} PrCoverage;

/*
 * Caps a signature needs; it is usable if (caps & need) != 0 for "any-of" types:
 *   OUI, MAC -> WIFI | BLE_ADDR     CID, SVC -> BLE_FIELDS     NAME -> BLE
 *   SSID -> WIFI     IEOUI -> WIFI_IE     TAG -> TAGS | BLE_FIELDS
 *   (a backend verdict tag stands for raw BLE fields the Burned FW reports itself)
 */
PrCapMask pr_sig_required_caps(const PrSignature* sig);

/*
 * Coverage of `cat` under `caps`. DRONE also counts the built-in Remote ID rule
 * as one extra rule (usable with PR_CAP_RID). A category with no rules at all
 * (and, for DRONE, no RID cap) is PrCoverNone.
 */
PrCoverage pr_sigdb_coverage(const PrSignatureDb* db, PrCategory cat, PrCapMask caps);

/* Token helpers (also used by the UI). */
const char* pr_category_token(PrCategory cat); /* "BODYCAM" ... */
const char* pr_category_name(PrCategory cat); /* "Body camera" ... */
const char* pr_category_short(PrCategory cat); /* 4 chars: "BCAM" "GLAS" "MDT " "DRON" "HCAM" "ALPR" */
const char* pr_confidence_token(PrConfidence conf); /* "LOW" "MED" "HIGH" */
const char* pr_sigtype_token(PrSigType type); /* "OUI" ... */

#ifdef __cplusplus
}
#endif
