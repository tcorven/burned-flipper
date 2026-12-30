/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 T. Corven
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/*
 * Scripted line generator for demo mode (no ESP32 needed). Produces the same
 * text lines the ESP32 would send; they are fed through the normal parser.
 */
typedef struct PrDemo PrDemo;

PrDemo* pr_demo_alloc(void);
void pr_demo_free(PrDemo* demo);

/*
 * If a line is due at `now_ms`, write it (sealed with checksum, no CR/LF)
 * into buf and return true. Call repeatedly until it returns false.
 */
bool pr_demo_next(PrDemo* demo, uint32_t now_ms, char* buf, size_t size);
