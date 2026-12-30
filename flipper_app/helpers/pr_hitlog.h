/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 T. Corven
 */
/*
 * Burned — rolling hit log, file part (see DESIGN.md §11).
 *
 * SD:/apps_data/burned/hits.csv keeps the PR_HITLOG_MAX most recent hits, oldest
 * first. Rows are formatted immediately and queued in RAM; pr_hitlog_flush() writes them.
 * The object has its own mutex: every function is thread-safe and independent of the
 * app's tracker mutex. Never call these while holding the tracker mutex (file I/O).
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <storage/storage.h>
#include "../core/pr_hitlog.h"

#define PR_HITLOG_PATH     APP_DATA_PATH("hits.csv")
#define PR_HITLOG_TMP_PATH APP_DATA_PATH("hits.tmp")
#define PR_HITLOG_OLD_PATH APP_DATA_PATH("hits_old.csv")
#define PR_HITLOG_QUEUE    4 /* rows buffered in RAM before a forced flush */

typedef struct PrHitLog PrHitLog;

/* Counts existing rows (streaming); a file with a foreign header is moved to hits_old.csv. */
PrHitLog* pr_hitlog_alloc(Storage* storage);
/* Flushes pending rows, then frees. */
void pr_hitlog_free(PrHitLog* log);

/*
 * Format one hit (RTC time, now) and queue it. `dev` is a private copy. event is "NEW" or
 * "UPGRADE"; backend is "Marauder", "Burned FW" or "Demo". Flushes first if the queue is full.
 */
void pr_hitlog_add(
    PrHitLog* log,
    const char* event,
    const char* backend,
    const PrDevice* dev,
    bool safe_mode);

/* Write pending rows now. Returns true when nothing is left pending. Keeps rows on failure. */
bool pr_hitlog_flush(PrHitLog* log);
/* Worker housekeeping: flush if rows are pending (backs off 5 s after an SD error). */
void pr_hitlog_tick(PrHitLog* log);

/* Drop pending rows and reset hits.csv to just the header. Returns false on SD error. */
bool pr_hitlog_clear(PrHitLog* log);

/* Rows logged (on disk + pending), at most PR_HITLOG_MAX. */
uint32_t pr_hitlog_count(PrHitLog* log);
/* "2026-11-24 21:58" of the newest hit. Returns false (out = "") if the log is empty. */
bool pr_hitlog_last_time(PrHitLog* log, char out[17]);
