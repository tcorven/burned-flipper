/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 T. Corven
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef struct PrApp PrApp;
typedef struct PrWorker PrWorker;

/* Bits returned by pr_worker_take_flags(). */
#define PR_FLAG_REFRESH (1u << 0) /* periodic: counts / list may have changed */
#define PR_FLAG_NEW     (1u << 1) /* a device was added or upgraded */
#define PR_FLAG_LINK    (1u << 2) /* link state changed */
#define PR_FLAG_ERROR   (1u << 3) /* worker failed to start (see link.error) */

PrWorker* pr_worker_alloc(PrApp* app);
void pr_worker_free(PrWorker* worker); /* stops if still running */
void pr_worker_start(PrWorker* worker);
void pr_worker_stop(PrWorker* worker);

/* Returns and clears pending flags; re-arms the custom-event notification. */
uint32_t pr_worker_take_flags(PrWorker* worker);
