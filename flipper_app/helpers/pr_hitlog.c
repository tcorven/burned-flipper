/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 T. Corven
 */
#include "pr_hitlog.h"
#include "pr_storage.h"

#include <furi.h>
#include <furi_hal_rtc.h>

#define TAG "PrHitLog"

#define PR_HITLOG_RBUF       96 /* streaming read buffer (stack) */
#define PR_HITLOG_RETRY_MS   5000
#define PR_HITLOG_TIME_LEN   19 /* "YYYY-MM-DD HH:MM:SS" */

struct PrHitLog {
    Storage* storage;
    FuriMutex* mutex;
    File* file; /* append / rewrite target */
    File* src; /* rewrite source */

    uint32_t disk_rows; /* data rows in hits.csv */
    bool have_header; /* hits.csv exists and starts with the header */
    bool needs_nl; /* file does not end with '\n' (interrupted write) */
    char last_time[PR_HITLOG_TIME_LEN + 1]; /* time of newest row, "" if none */

    bool retry_wait;
    uint32_t retry_tick;

    uint8_t pending;
    uint16_t row_len[PR_HITLOG_QUEUE];
    char rows[PR_HITLOG_QUEUE][PR_HITLOG_ROW_MAX];
};

/* ---- streaming record reader ---- */

#define REC_START  1u /* first chunk of a record */
#define REC_END    2u /* chunk ends with the record's terminating '\n' */
#define REC_EOFEND 4u /* record ended at EOF without '\n' (data == NULL, len 0) */

typedef bool (*PrChunkCb)(void* ctx, const char* data, size_t len, uint32_t flags);

/*
 * Read the file in small blocks and hand it to `cb` as chunks of CSV records. A record ends at
 * a '\n' outside double quotes, so quoted fields containing newlines stay in one record.
 * Records of any length work: they simply arrive as several chunks. Returns false on callback
 * abort.
 */
static bool pr_hitlog_stream(File* f, PrChunkCb cb, void* ctx) {
    uint8_t buf[PR_HITLOG_RBUF];
    bool in_quotes = false;
    bool rec_new = true;
    size_t n;
    while((n = storage_file_read(f, buf, sizeof(buf))) > 0) {
        size_t seg = 0;
        for(size_t i = 0; i < n; i++) {
            if(buf[i] == '"') {
                in_quotes = !in_quotes;
            } else if(buf[i] == '\n' && !in_quotes) {
                uint32_t fl = REC_END | (rec_new ? REC_START : 0u);
                if(!cb(ctx, (const char*)&buf[seg], i + 1 - seg, fl)) return false;
                rec_new = true;
                seg = i + 1;
            }
        }
        if(seg < n) {
            if(!cb(ctx, (const char*)&buf[seg], n - seg, rec_new ? REC_START : 0u)) return false;
            rec_new = false;
        }
    }
    if(!rec_new) return cb(ctx, NULL, 0, REC_EOFEND);
    return true;
}

typedef enum { KindHeader, KindData, KindBlank } RecKind;

/* Shared record classification: first record = header, '\n'/"\r\n" alone = blank. */
typedef struct {
    bool header_seen;
    RecKind kind;
    uint32_t data_idx; /* data rows seen so far */
} RecTrack;

static void rec_track(RecTrack* t, const char* data, size_t len, uint32_t flags) {
    if(!(flags & REC_START)) return;
    bool blank = (flags & REC_END) &&
                 ((len == 1 && data[0] == '\n') || (len == 2 && data[0] == '\r' && data[1] == '\n'));
    if(!t->header_seen) {
        t->header_seen = true;
        t->kind = KindHeader;
    } else if(blank) {
        t->kind = KindBlank;
    } else {
        t->kind = KindData;
        t->data_idx++;
    }
}

/* ---- scanning at alloc: header check, row count, last time ---- */

typedef struct {
    RecTrack t;
    char head[96]; /* first record, prefix (header is 88 chars + EOL) */
    size_t head_len; /* length of the first record (may exceed head[]) */
    char tm[PR_HITLOG_TIME_LEN];
    size_t tm_len;
    char last_tm[PR_HITLOG_TIME_LEN + 1];
    uint32_t rows;
    char last_byte;
} ScanCtx;

static bool scan_cb(void* vctx, const char* data, size_t len, uint32_t flags) {
    ScanCtx* c = vctx;
    if(flags & REC_EOFEND) {
        c->last_byte = 'x'; /* unterminated tail */
        return true;
    }
    c->last_byte = data[len - 1];
    rec_track(&c->t, data, len, flags);
    if(flags & REC_START) c->tm_len = 0;
    switch(c->t.kind) {
    case KindHeader:
        for(size_t i = 0; i < len; i++) {
            if(c->head_len < sizeof(c->head)) c->head[c->head_len] = data[i];
            c->head_len++;
        }
        break;
    case KindData:
        if(flags & REC_START) c->rows++;
        for(size_t i = 0; i < len && c->tm_len < PR_HITLOG_TIME_LEN; i++) {
            c->tm[c->tm_len++] = data[i];
        }
        if(c->tm_len == PR_HITLOG_TIME_LEN) {
            memcpy(c->last_tm, c->tm, PR_HITLOG_TIME_LEN);
            c->last_tm[PR_HITLOG_TIME_LEN] = '\0';
        }
        break;
    default:
        break;
    }
    return true;
}

static bool header_ok(const ScanCtx* c) {
    size_t hl = strlen(pr_hitlog_header);
    if(hl + 2 > sizeof(c->head)) return false; /* header outgrew the capture buffer */
    if(c->head_len == hl + 1) return memcmp(c->head, pr_hitlog_header, hl) == 0 && c->head[hl] == '\n';
    if(c->head_len == hl + 2) /* CRLF */
        return memcmp(c->head, pr_hitlog_header, hl) == 0 && c->head[hl] == '\r' &&
               c->head[hl + 1] == '\n';
    return false;
}

static bool time_plausible(const char* s) {
    return s[0] >= '0' && s[0] <= '9' && s[4] == '-' && s[7] == '-' && s[10] == ' ' &&
           s[13] == ':' && s[16] == ':';
}

static void pr_hitlog_load(PrHitLog* h) {
    h->disk_rows = 0;
    h->have_header = false;
    h->needs_nl = false;
    h->last_time[0] = '\0';

    /* A rewrite interrupted between remove and rename leaves only hits.tmp: recover it. */
    if(!storage_common_exists(h->storage, PR_HITLOG_PATH) &&
       storage_common_exists(h->storage, PR_HITLOG_TMP_PATH)) {
        FURI_LOG_W(TAG, "Recovering hits.tmp");
        storage_common_rename(h->storage, PR_HITLOG_TMP_PATH, PR_HITLOG_PATH);
    }
    storage_common_remove(h->storage, PR_HITLOG_TMP_PATH); /* stale temp file, if any */

    if(!storage_file_open(h->src, PR_HITLOG_PATH, FSAM_READ, FSOM_OPEN_EXISTING)) {
        storage_file_close(h->src);
        return; /* missing: created with the header on first write */
    }

    ScanCtx* c = malloc(sizeof(ScanCtx));
    memset(c, 0, sizeof(*c));
    bool empty = storage_file_size(h->src) == 0;
    if(!empty) pr_hitlog_stream(h->src, scan_cb, c);
    storage_file_close(h->src);

    if(empty) {
        /* nothing to keep */
    } else if(!header_ok(c)) {
        FURI_LOG_W(TAG, "Foreign hits.csv -> hits_old.csv");
        storage_common_remove(h->storage, PR_HITLOG_OLD_PATH);
        if(storage_common_rename(h->storage, PR_HITLOG_PATH, PR_HITLOG_OLD_PATH) != FSE_OK) {
            FURI_LOG_E(TAG, "Cannot move foreign hits.csv");
        }
    } else {
        h->have_header = true;
        h->disk_rows = c->rows;
        h->needs_nl = c->last_byte != '\n';
        if(c->rows && time_plausible(c->last_tm)) {
            memcpy(h->last_time, c->last_tm, PR_HITLOG_TIME_LEN);
            h->last_time[PR_HITLOG_TIME_LEN] = '\0';
        }
    }
    free(c);
    FURI_LOG_I(TAG, "hits.csv: %lu rows", (unsigned long)h->disk_rows);
}

/* ---- flushing ---- */

static bool write_all(File* f, const void* d, size_t n) {
    return storage_file_write(f, d, n) == n;
}

static bool write_header(File* f) {
    return write_all(f, pr_hitlog_header, strlen(pr_hitlog_header)) && write_all(f, "\n", 1);
}

/* Remove the first `n` queued rows. */
static void queue_drop_front(PrHitLog* h, uint8_t n) {
    if(n == 0) return;
    if(n >= h->pending) {
        h->pending = 0;
        return;
    }
    uint8_t keep = h->pending - n;
    memmove(h->rows[0], h->rows[n], (size_t)keep * PR_HITLOG_ROW_MAX);
    memmove(&h->row_len[0], &h->row_len[n], (size_t)keep * sizeof(h->row_len[0]));
    h->pending = keep;
}

static bool flush_append(PrHitLog* h) {
    uint8_t written = 0;
    bool ok = false;
    do {
        if(!storage_file_open(
               h->file, PR_HITLOG_PATH, FSAM_WRITE,
               h->have_header ? FSOM_OPEN_APPEND : FSOM_CREATE_ALWAYS)) {
            FURI_LOG_E(TAG, "Cannot open hits.csv: %s", storage_file_get_error_desc(h->file));
            break;
        }
        if(storage_file_size(h->file) == 0) {
            h->needs_nl = false;
            if(!write_header(h->file)) {
                FURI_LOG_E(TAG, "Header write failed");
                break;
            }
            h->have_header = true;
        } else if(h->needs_nl) {
            if(!write_all(h->file, "\n", 1)) break;
            h->needs_nl = false;
        }
        ok = true;
        for(uint8_t i = 0; i < h->pending; i++) {
            if(!write_all(h->file, h->rows[i], h->row_len[i])) {
                FURI_LOG_E(TAG, "Row write failed");
                h->needs_nl = true; /* may have left a partial row */
                ok = false;
                break;
            }
            written++;
        }
        storage_file_sync(h->file);
    } while(false);
    storage_file_close(h->file);
    h->disk_rows += written;
    queue_drop_front(h, written);
    return ok;
}

typedef struct {
    RecTrack t;
    File* out;
    uint32_t drop;
    uint32_t copied;
    bool skipping;
    bool failed;
} CopyCtx;

static bool copy_cb(void* vctx, const char* data, size_t len, uint32_t flags) {
    CopyCtx* c = vctx;
    if(flags & REC_EOFEND) {
        if(!c->skipping && c->t.kind == KindData && !write_all(c->out, "\n", 1)) c->failed = true;
        return !c->failed;
    }
    rec_track(&c->t, data, len, flags);
    if(flags & REC_START) {
        switch(c->t.kind) {
        case KindData:
            c->skipping = (c->t.data_idx - 1) < c->drop;
            if(!c->skipping) c->copied++;
            break;
        default: /* header (rewritten by the caller) and blank lines are not copied */
            c->skipping = true;
            break;
        }
    }
    if(!c->skipping && !write_all(c->out, data, len)) c->failed = true;
    return !c->failed;
}

static bool flush_rewrite(PrHitLog* h, uint32_t drop) {
    bool ok = false;
    CopyCtx* c = malloc(sizeof(CopyCtx));
    memset(c, 0, sizeof(*c));
    c->out = h->file;
    c->drop = drop;
    do {
        if(!storage_file_open(h->src, PR_HITLOG_PATH, FSAM_READ, FSOM_OPEN_EXISTING)) {
            FURI_LOG_E(TAG, "Cannot read hits.csv");
            break;
        }
        if(!storage_file_open(h->file, PR_HITLOG_TMP_PATH, FSAM_WRITE, FSOM_CREATE_ALWAYS)) {
            FURI_LOG_E(TAG, "Cannot create hits.tmp: %s", storage_file_get_error_desc(h->file));
            break;
        }
        if(!write_header(h->file)) break;
        pr_hitlog_stream(h->src, copy_cb, c);
        if(c->failed) break;
        bool rows_ok = true;
        for(uint8_t i = 0; i < h->pending; i++) {
            if(!write_all(h->file, h->rows[i], h->row_len[i])) {
                rows_ok = false;
                break;
            }
        }
        if(!rows_ok) break;
        storage_file_sync(h->file);
        ok = true;
    } while(false);
    storage_file_close(h->src);
    storage_file_close(h->file);

    if(ok) {
        /* remove + rename (rename onto an existing file is not allowed); pr_hitlog_load()
         * recovers hits.tmp if we are interrupted in between. */
        if(storage_common_remove(h->storage, PR_HITLOG_PATH) != FSE_OK ||
           storage_common_rename(h->storage, PR_HITLOG_TMP_PATH, PR_HITLOG_PATH) != FSE_OK) {
            FURI_LOG_E(TAG, "Replacing hits.csv failed");
            ok = false;
        }
    }
    if(ok) {
        h->disk_rows = c->copied + h->pending;
        h->pending = 0;
        h->needs_nl = false;
        h->have_header = true;
    } else {
        storage_common_remove(h->storage, PR_HITLOG_TMP_PATH);
    }
    free(c);
    return ok;
}

static bool flush_locked(PrHitLog* h) {
    if(h->pending == 0) return true;
    /* The user may delete hits.csv from the file manager while the app runs:
     * start a fresh file instead of failing to rewrite a missing one forever. */
    if(h->have_header && !storage_common_exists(h->storage, PR_HITLOG_PATH)) {
        FURI_LOG_W(TAG, "hits.csv was removed; starting a new one");
        h->have_header = false;
        h->disk_rows = 0;
        h->needs_nl = false;
    }
    bool ok;
    uint32_t drop = pr_hitlog_rows_to_drop(h->disk_rows, h->pending);
    if(drop == 0 || !h->have_header) {
        ok = flush_append(h);
    } else {
        ok = flush_rewrite(h, drop);
    }
    if(ok) {
        h->retry_wait = false;
    } else {
        h->retry_wait = true;
        h->retry_tick = furi_get_tick() + PR_HITLOG_RETRY_MS;
    }
    return ok && h->pending == 0;
}

/* ---- public ---- */

PrHitLog* pr_hitlog_alloc(Storage* storage) {
    PrHitLog* h = malloc(sizeof(PrHitLog));
    memset(h, 0, sizeof(*h));
    h->storage = storage;
    h->mutex = furi_mutex_alloc(FuriMutexTypeNormal);
    h->file = storage_file_alloc(storage);
    h->src = storage_file_alloc(storage);
    pr_storage_ensure_dirs(storage);
    pr_hitlog_load(h);
    return h;
}

void pr_hitlog_free(PrHitLog* h) {
    furi_check(h);
    furi_check(furi_mutex_acquire(h->mutex, FuriWaitForever) == FuriStatusOk);
    flush_locked(h);
    furi_check(furi_mutex_release(h->mutex) == FuriStatusOk);
    storage_file_free(h->file);
    storage_file_free(h->src);
    furi_mutex_free(h->mutex);
    free(h);
}

void pr_hitlog_add(
    PrHitLog* h,
    const char* event,
    const char* backend,
    const PrDevice* dev,
    bool safe_mode) {
    furi_check(h);
    PrHitMeta meta;
    memset(&meta, 0, sizeof(meta));
    DateTime dt;
    furi_hal_rtc_get_datetime(&dt);
    snprintf(
        meta.time, sizeof(meta.time), "%04u-%02u-%02u %02u:%02u:%02u", (unsigned)dt.year % 10000u,
        (unsigned)dt.month % 100u, (unsigned)dt.day % 100u, (unsigned)dt.hour % 100u,
        (unsigned)dt.minute % 100u, (unsigned)dt.second % 100u);
    meta.event = event;
    meta.backend = backend;
    meta.safe_mode = safe_mode;

    furi_check(furi_mutex_acquire(h->mutex, FuriWaitForever) == FuriStatusOk);
    if(h->pending >= PR_HITLOG_QUEUE) {
        flush_locked(h);
        if(h->pending >= PR_HITLOG_QUEUE) {
            /* SD keeps failing: drop the oldest queued row rather than grow */
            FURI_LOG_E(TAG, "Queue full, dropping oldest row");
            queue_drop_front(h, 1);
        }
    }
    size_t len = pr_hitlog_format_row(h->rows[h->pending], PR_HITLOG_ROW_MAX, &meta, dev);
    if(len == 0) {
        FURI_LOG_E(TAG, "Row does not fit");
    } else {
        h->row_len[h->pending] = (uint16_t)len;
        h->pending++;
        memcpy(h->last_time, meta.time, sizeof(h->last_time));
    }
    furi_check(furi_mutex_release(h->mutex) == FuriStatusOk);
}

bool pr_hitlog_flush(PrHitLog* h) {
    furi_check(h);
    furi_check(furi_mutex_acquire(h->mutex, FuriWaitForever) == FuriStatusOk);
    bool ok = flush_locked(h);
    furi_check(furi_mutex_release(h->mutex) == FuriStatusOk);
    return ok;
}

void pr_hitlog_tick(PrHitLog* h) {
    furi_check(h);
    furi_check(furi_mutex_acquire(h->mutex, FuriWaitForever) == FuriStatusOk);
    if(h->pending && (!h->retry_wait || (int32_t)(furi_get_tick() - h->retry_tick) >= 0)) {
        flush_locked(h);
    }
    furi_check(furi_mutex_release(h->mutex) == FuriStatusOk);
}

bool pr_hitlog_clear(PrHitLog* h) {
    furi_check(h);
    furi_check(furi_mutex_acquire(h->mutex, FuriWaitForever) == FuriStatusOk);
    h->pending = 0;
    bool ok = false;
    if(storage_file_open(h->file, PR_HITLOG_PATH, FSAM_WRITE, FSOM_CREATE_ALWAYS)) {
        ok = write_header(h->file);
        storage_file_sync(h->file);
    } else {
        FURI_LOG_E(TAG, "Clear: cannot open hits.csv");
    }
    storage_file_close(h->file);
    if(ok) {
        h->disk_rows = 0;
        h->have_header = true;
        h->needs_nl = false;
        h->last_time[0] = '\0';
        h->retry_wait = false;
    } else {
        FURI_LOG_E(TAG, "Clear failed");
    }
    furi_check(furi_mutex_release(h->mutex) == FuriStatusOk);
    return ok;
}

uint32_t pr_hitlog_count(PrHitLog* h) {
    furi_check(h);
    furi_check(furi_mutex_acquire(h->mutex, FuriWaitForever) == FuriStatusOk);
    uint32_t n = h->disk_rows + h->pending;
    furi_check(furi_mutex_release(h->mutex) == FuriStatusOk);
    return n > PR_HITLOG_MAX ? PR_HITLOG_MAX : n;
}

bool pr_hitlog_last_time(PrHitLog* h, char out[17]) {
    furi_check(h);
    furi_check(furi_mutex_acquire(h->mutex, FuriWaitForever) == FuriStatusOk);
    bool has = h->last_time[0] != '\0';
    if(has) memcpy(out, h->last_time, 16);
    out[has ? 16 : 0] = '\0';
    furi_check(furi_mutex_release(h->mutex) == FuriStatusOk);
    return has;
}
