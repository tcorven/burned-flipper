/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 T. Corven
 *
 * Additional permission under GNU GPL version 3 section 7:
 * see esp32_companion/LICENSE-EXCEPTION.md
 */
/*
 * Burned ESP32 companion - user configuration.
 * Edit this file, then re-flash. RECEIVE-ONLY firmware: nothing here enables
 * any transmitting feature.
 */
#pragma once

#define PR_FW_VERSION "1.1.0"

/* ---------------------------------------------------------------------------
 * Board preset - leave exactly ONE uncommented.
 *
 * PR_BOARD_ESP32_WROOM  (default)
 *     ESP32-WROOM-32 / -32E / -32U boards: Flipper WROOM add-on boards,
 *     ESP32 DevKitC / DevKit V1, NodeMCU-32S. Wi-Fi + Bluetooth (caps "WB").
 *     Arduino IDE: Tools > Board > esp32 > "ESP32 Dev Module",
 *                  Tools > Partition Scheme > "Huge APP (3MB No OTA/1MB SPIFFS)".
 *     UART: Serial = UART0 on GPIO1 (TX) / GPIO3 (RX) - the SAME pins Marauder
 *     uses, so a board that already talks to the Flipper with Marauder needs
 *     no rewiring:  Flipper pin 13 (TX) -> GPIO3 (RX0),
 *                   Flipper pin 14 (RX) <- GPIO1 (TX0).
 *     If YOUR board is instead wired to GPIO16/17, also uncomment
 *     PR_WROOM_WIRED_UART2 below.
 *
 * PR_BOARD_FLIPPER_DEVBOARD_S2
 *     Official Flipper Zero Wi-Fi devboard (ESP32-S2). Wi-Fi only (caps "W").
 *
 * PR_BOARD_CUSTOM
 *     Anything else (S3 / C3 / C5 / C6 / XIAO ...): set PR_USE_SERIAL1 and the
 *     pins yourself. On chips with native USB, `Serial` is USB-CDC, NOT the
 *     header pins. Examples: XIAO ESP32-S3 RX 44 / TX 43; ESP32-S3 DevKitC RX 18 / TX 17.
 * ------------------------------------------------------------------------- */
#define PR_BOARD_ESP32_WROOM
// #define PR_BOARD_FLIPPER_DEVBOARD_S2
// #define PR_BOARD_CUSTOM

/* WROOM only: board wired to UART2 pins instead of UART0. */
// #define PR_WROOM_WIRED_UART2

/* PR_BOARD_CUSTOM only: */
// #define PR_USE_SERIAL1
// #define PR_UART_RX_PIN 18
// #define PR_UART_TX_PIN 17

#if (defined(PR_BOARD_ESP32_WROOM) + defined(PR_BOARD_FLIPPER_DEVBOARD_S2) + \
     defined(PR_BOARD_CUSTOM)) != 1
#error "config.h: uncomment exactly one PR_BOARD_* preset"
#endif

/* Catch the most common mistake: the wrong board selected in the IDE.
 * (Arduino.h, included first by the sketch, provides the CONFIG_IDF_TARGET_* macro.) */
#if defined(PR_BOARD_ESP32_WROOM) && !defined(CONFIG_IDF_TARGET_ESP32)
#error "config.h selects PR_BOARD_ESP32_WROOM, but the IDE board is not a classic ESP32: choose Tools > Board > esp32 > ESP32 Dev Module"
#endif
#if defined(PR_BOARD_FLIPPER_DEVBOARD_S2) && !defined(CONFIG_IDF_TARGET_ESP32S2)
#error "config.h selects PR_BOARD_FLIPPER_DEVBOARD_S2, but the IDE board is not an ESP32-S2"
#endif

#if defined(PR_BOARD_ESP32_WROOM) && defined(PR_WROOM_WIRED_UART2)
#define PR_USE_SERIAL1 /* UART1 peripheral routed to the UART2 header pins */
#define PR_UART_RX_PIN 16 /* ESP RX <- Flipper pin 13 (TX) */
#define PR_UART_TX_PIN 17 /* ESP TX -> Flipper pin 14 (RX) */
#endif

#ifdef PR_USE_SERIAL1
#ifndef PR_UART_RX_PIN
#error "PR_USE_SERIAL1 needs PR_UART_RX_PIN and PR_UART_TX_PIN in config.h"
#endif
#ifndef PR_UART_TX_PIN
#error "PR_USE_SERIAL1 needs PR_UART_RX_PIN and PR_UART_TX_PIN in config.h"
#endif
#define PR_UART Serial1
#else
#define PR_UART Serial
#endif

#define PR_BAUD 115200

/* ---------------------------------------------------------------------------
 * Radio / timing (DESIGN.md section 7)
 * ------------------------------------------------------------------------- */
#define PR_BLE_WINDOW_MS 3000   /* passive BLE scan window                     */
#define PR_WIFI_DWELL_MS 250    /* time on each Wi-Fi channel while hopping    */
#define PR_WIFI_CH_MIN 1
#define PR_WIFI_CH_MAX 13       /* use 11 for strict US regulatory domain      */
#define PR_DEDUP_MS 1000        /* re-emit the same MAC+line type at most this often */
#define PR_STAT_MS 5000         /* STAT line period                            */

/* Uncomment to build without BLE even on chips that have it. */
// #define PR_DISABLE_BLE

/* ---------------------------------------------------------------------------
 * Queues / buffers
 * ------------------------------------------------------------------------- */
#define PR_QUEUE_LEN 48         /* events between radio callbacks and loop()   */
#define PR_MAX_EVENTS_PER_LOOP 24 /* keep loop() responsive to UART commands   */
#define PR_CMD_BUF 96           /* longest accepted command line               */
