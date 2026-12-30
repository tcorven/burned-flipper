/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 T. Corven
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <storage/storage.h>
#include "../core/pr_signatures.h"

#define PR_SIGNATURES_PATH         APP_DATA_PATH("signatures.txt")
#define PR_SIGNATURES_TMP_PATH     APP_DATA_PATH("signatures.tmp")
#define PR_SIGNATURES_DEFAULT_PATH APP_ASSETS_PATH("signatures_default.txt")
#define PR_LOG_DIR                 APP_DATA_PATH("logs")
/* Upper bound on signatures loaded from a file (cap on a runaway file; not allocated). */
#ifndef PR_SIG_CAPACITY
#define PR_SIG_CAPACITY 512
#endif

/* Where the loaded signatures came from. */
typedef enum {
    PrSigSrcNone = 0, /* nothing could be loaded: the app runs with an empty table */
    PrSigSrcSd, /* SD:/apps_data/burned/signatures.txt */
    PrSigSrcAsset, /* shipped defaults (SD:/apps_assets/burned/signatures_default.txt) */
} PrSigSource;

/* Create app data dir + logs dir. */
void pr_storage_ensure_dirs(Storage* storage);

/* Copy the shipped default asset over signatures.txt (overwrites). */
bool pr_storage_restore_default_signatures(Storage* storage);

/* Copy the asset to signatures.txt only if that file does not exist. */
void pr_storage_ensure_signatures(Storage* storage);

/*
 * (Re)load signatures into db: frees the previous storage, then reads signatures.txt twice
 * (pass 1: count valid lines and sum pool bytes; pass 2: add) into exactly-sized heap
 * buffers. If signatures.txt is unreadable or yields 0 signatures, the asset file is loaded
 * the same way. Returns the source; PrSigSrcNone leaves db empty (items == NULL).
 * Only call while nothing reads db (no scan running).
 */
PrSigSource pr_storage_load_signatures(Storage* storage, PrSignatureDb* db);

/* Free the heap buffers of db and reset it to an empty table. */
void pr_storage_free_signatures(PrSignatureDb* db);
