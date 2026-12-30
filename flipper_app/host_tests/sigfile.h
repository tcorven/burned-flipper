/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 T. Corven
 */
/* Test helper: load files/signatures_default.txt like the app does (line by line, two passes:
 * count + size the pool, then add). Header-only; include from one translation unit. */
#pragma once
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pr_signatures.h"

#define SIGFILE_DEFAULT "../files/signatures_default.txt"
#define SIGFILE_LINE_MAX 160

/* Declare a small synthetic db on the stack: SMALLDB(d, 4 items, 256 pool bytes). */
#define SMALLDB(name, n_items, n_pool) \
    PrSigEntry name##_items[n_items]; \
    char name##_pool[n_pool]; \
    PrSignatureDb name; \
    pr_sigdb_init(&name, name##_items, (n_items), name##_pool, (n_pool))

typedef struct {
    size_t lines; /* all lines, comments included */
    size_t sigs; /* valid signatures */
    size_t pool; /* sum of pr_sig_pool_bytes (no dedupe) */
} SigFileStats;

/* Calls cb(line, ctx) for every line (newline stripped). Returns false if unreadable. */
static bool sigfile_each_line(const char* path, void (*cb)(const char*, void*), void* ctx) {
    char line[SIGFILE_LINE_MAX];
    FILE* f = fopen(path, "r");
    if(!f) return false;
    while(fgets(line, sizeof(line), f)) {
        size_t n = strlen(line);
        while(n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r')) line[--n] = '\0';
        cb(line, ctx);
    }
    fclose(f);
    return true;
}

static void sigfile_pass1(const char* line, void* ctx) {
    SigFileStats* st = ctx;
    PrSignature s;
    st->lines++;
    if(pr_sigdb_parse_line(line, &s)) {
        st->sigs++;
        st->pool += pr_sig_pool_bytes(&s);
    }
}

static void sigfile_pass2(const char* line, void* ctx) {
    PrSignatureDb* db = ctx;
    PrSignature s;
    if(pr_sigdb_parse_line(line, &s)) (void)pr_sigdb_add(db, &s);
}

/* Two-pass load into exactly-sized heap buffers. Returns signatures loaded (0 on failure). */
static size_t sigfile_load(PrSignatureDb* db, const char* path, SigFileStats* stats_out) {
    SigFileStats st = {0, 0, 0};
    PrSigEntry* items;
    char* pool;
    memset(db, 0, sizeof(*db));
    if(!sigfile_each_line(path, sigfile_pass1, &st) || st.sigs == 0) return 0;
    items = malloc(sizeof(PrSigEntry) * st.sigs);
    pool = malloc(st.pool);
    pr_sigdb_init(db, items, st.sigs, pool, st.pool);
    sigfile_each_line(path, sigfile_pass2, db);
    if(stats_out) *stats_out = st;
    return db->count;
}

static void sigfile_free(PrSignatureDb* db) {
    free(db->items);
    free(db->pool);
    memset(db, 0, sizeof(*db));
}
