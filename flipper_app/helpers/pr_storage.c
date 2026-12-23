/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 T. Corven
 */
#include "pr_storage.h"

#include <furi.h>

#define TAG "PrStorage"

void pr_storage_ensure_dirs(Storage* storage) {
    storage_simply_mkdir(storage, STORAGE_APP_DATA_PATH_PREFIX);
    storage_simply_mkdir(storage, PR_LOG_DIR);
}

bool pr_storage_restore_default_signatures(Storage* storage) {
    bool ok = false;
    do {
        /* copy to a temp file first so a failed copy never destroys the current file */
        storage_common_remove(storage, PR_SIGNATURES_TMP_PATH);
        if(storage_common_copy(storage, PR_SIGNATURES_DEFAULT_PATH, PR_SIGNATURES_TMP_PATH) !=
           FSE_OK)
            break;
        storage_common_remove(storage, PR_SIGNATURES_PATH);
        if(storage_common_rename(storage, PR_SIGNATURES_TMP_PATH, PR_SIGNATURES_PATH) != FSE_OK)
            break;
        ok = true;
    } while(false);
    if(!ok) {
        storage_common_remove(storage, PR_SIGNATURES_TMP_PATH);
        FURI_LOG_E(TAG, "Restoring default signatures failed");
    }
    return ok;
}

void pr_storage_ensure_signatures(Storage* storage) {
    if(!storage_file_exists(storage, PR_SIGNATURES_PATH)) {
        FURI_LOG_I(TAG, "Copying default signatures");
        pr_storage_restore_default_signatures(storage);
    }
}

void pr_storage_free_signatures(PrSignatureDb* db) {
    free(db->items);
    free(db->pool);
    pr_sigdb_init(db, NULL, 0, NULL, 0);
}

#define PR_LINE_BUF  160
#define PR_CHUNK_BUF 128

typedef struct {
    size_t sigs;
    size_t pool;
} PrSigSizing;

typedef struct {
    PrSigSizing* sizing; /* pass 1 */
    PrSignatureDb* db; /* pass 2 */
} PrSigPass;

static void pr_storage_handle_line(PrSigPass* pass, const char* line) {
    PrSignature sig;
    if(!pr_sigdb_parse_line(line, &sig)) return;
    if(pass->sizing) {
        if(pass->sizing->sigs >= PR_SIG_CAPACITY) return;
        pass->sizing->sigs++;
        pass->sizing->pool += pr_sig_pool_bytes(&sig);
    } else if(!pr_sigdb_add(pass->db, &sig)) {
        FURI_LOG_W(TAG, "Signature table full");
    }
}

/* Read `path` line by line (small buffers, never the whole file). False if unreadable. */
static bool pr_storage_read_lines(Storage* storage, const char* path, PrSigPass* pass) {
    File* file = storage_file_alloc(storage);
    bool opened = storage_file_open(file, path, FSAM_READ, FSOM_OPEN_EXISTING);
    if(opened) {
        uint8_t* chunk = malloc(PR_CHUNK_BUF);
        char* line = malloc(PR_LINE_BUF);
        size_t len = 0;
        bool overflow = false;
        size_t n;
        while((n = storage_file_read(file, chunk, PR_CHUNK_BUF)) > 0) {
            for(size_t i = 0; i < n; i++) {
                char c = (char)chunk[i];
                if(c == '\n') {
                    if(!overflow) {
                        line[len] = '\0';
                        pr_storage_handle_line(pass, line);
                    }
                    len = 0;
                    overflow = false;
                } else if(c != '\r') {
                    if(len < PR_LINE_BUF - 1) {
                        line[len++] = c;
                    } else {
                        overflow = true;
                    }
                }
            }
        }
        if(len > 0 && !overflow) {
            line[len] = '\0';
            pr_storage_handle_line(pass, line);
        }
        free(line);
        free(chunk);
    }
    storage_file_close(file);
    storage_file_free(file);
    return opened;
}

/* Two-pass load of one file into db. Returns the number of signatures loaded (0 on failure). */
static size_t pr_storage_load_file(Storage* storage, const char* path, PrSignatureDb* db) {
    PrSigSizing sizing = {0, 0};
    PrSigPass pass = {.sizing = &sizing, .db = NULL};
    if(!pr_storage_read_lines(storage, path, &pass) || sizing.sigs == 0) return 0;

    PrSigEntry* items = malloc(sizeof(PrSigEntry) * sizing.sigs);
    char* pool = malloc(sizing.pool);
    pr_sigdb_init(db, items, sizing.sigs, pool, sizing.pool);

    pass.sizing = NULL;
    pass.db = db;
    /* The file could change between the passes (it is only read here, but be defensive):
     * pr_sigdb_add refuses what does not fit, so the db stays consistent. */
    pr_storage_read_lines(storage, path, &pass);
    if(db->count == 0) pr_storage_free_signatures(db);
    return db->count;
}

PrSigSource pr_storage_load_signatures(Storage* storage, PrSignatureDb* db) {
    PrSigSource src = PrSigSrcNone;
    pr_storage_free_signatures(db);

    if(pr_storage_load_file(storage, PR_SIGNATURES_PATH, db) > 0) {
        src = PrSigSrcSd;
    } else {
        FURI_LOG_W(TAG, "No usable signatures.txt, loading shipped defaults");
        if(pr_storage_load_file(storage, PR_SIGNATURES_DEFAULT_PATH, db) > 0) {
            src = PrSigSrcAsset;
        } else {
            FURI_LOG_E(TAG, "No signatures could be loaded");
        }
    }
    FURI_LOG_I(
        TAG, "%u signatures, %u pool bytes (src=%d)", (unsigned)db->count,
        (unsigned)db->pool_used, (int)src);
    return src;
}
