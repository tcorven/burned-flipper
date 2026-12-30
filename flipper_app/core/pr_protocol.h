/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 T. Corven
 */
/*
 * Burned — ESP32 <-> Flipper line protocol (see DESIGN.md §3).
 *
 *   $PR,<TYPE>,<field>,<field>...[*HH]\n
 *
 * HH = two upper-case hex digits, XOR of every byte after '$' and before '*'.
 * The checksum is optional on input (so you can type lines by hand on a
 * USB-UART bridge) but, when present, it must be correct.
 * An empty / unknown field is written as "-".
 */
#pragma once

#include "pr_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* XOR checksum of `len` bytes. */
uint8_t pr_protocol_checksum(const char* data, size_t len);

/* "AA:BB:CC:DD:EE:FF" (upper-case). `out` must hold 18 bytes. */
void pr_protocol_format_mac(const uint8_t mac[PR_MAC_LEN], char out[18]);

/* Accepts "aa:bb:cc:dd:ee:ff" or "AA-BB-..." ; returns false if malformed. */
bool pr_protocol_parse_mac(const char* s, uint8_t mac[PR_MAC_LEN]);

/*
 * Parse one complete line (no trailing CR/LF; leading '$' required).
 * Zeroes *out first. Returns false (and out->type = PrMsgNone) for
 * malformed lines, unknown types or a wrong checksum.
 */
bool pr_protocol_parse_line(const char* line, PrMessage* out);

/*
 * Build "$PR,CMD,<cmd>[,<arg>]*HH\n" into buf. arg may be NULL.
 * Returns length written (excluding NUL), or 0 if buf too small.
 * Commands: "START" (arg "A" all / "B" BLE only / "W" Wi-Fi only), "STOP", "PING".
 */
size_t pr_protocol_build_command(char* buf, size_t size, const char* cmd, const char* arg);

/*
 * Append "*HH\n" to a line that starts with '$' and is NUL-terminated in buf.
 * Returns new length, or 0 if it does not fit. (Used by the demo generator.)
 */
size_t pr_protocol_seal_line(char* buf, size_t size);

/* Byte-wise line assembler for the UART stream. */
typedef struct {
    char buf[PR_LINE_MAX + 1];
    size_t len;
    bool overflow; /* current line too long: discard until next '\n' */
} PrLineAssembler;

void pr_line_assembler_reset(PrLineAssembler* a);

/*
 * Feed one byte. When it completes a non-empty line, returns true and sets
 * *out_line to a NUL-terminated string (CR/LF stripped) that stays valid until
 * the next call. Lines that overflowed PR_LINE_MAX are silently dropped.
 */
bool pr_line_assembler_feed(PrLineAssembler* a, char c, const char** out_line);

#ifdef __cplusplus
}
#endif
