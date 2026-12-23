/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 T. Corven
 */
#pragma once

#include <stdbool.h>
#include <storage/storage.h>
#include "../core/pr_tracker.h"

typedef struct PrLogger PrLogger;

PrLogger* pr_logger_alloc(Storage* storage);
void pr_logger_free(PrLogger* logger);

/* Open a new pr_<unix_time>.csv. Returns false on failure. */
bool pr_logger_open(PrLogger* logger);
void pr_logger_close(PrLogger* logger);
bool pr_logger_is_open(const PrLogger* logger);

/*
 * Write one row. event: "NEW", "UPGRADE" or "RID". `dev` is a private copy
 * (call without holding the app mutex). RID rows are limited to 1/s/device.
 */
void pr_logger_log(PrLogger* logger, const char* event, const PrDevice* dev, bool safe_mode);
