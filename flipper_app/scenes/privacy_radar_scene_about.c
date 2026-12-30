/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 T. Corven
 */
#include "../privacy_radar_i.h"

static const char about_text[] =
    "BURNED: SURVEILLANCE DETECTOR\nv" PR_APP_VERSION "\n"
    "(C) 2026 T. Corven\n"
    "Educational counter-surveillance awareness tool (proof of concept).\n"
    "\n"
    "HARDWARE\n"
    "Flipper Zero running Momentum firmware plus an ESP32 board connected by UART "
    "(115200 baud) to the GPIO header: TX/RX/GND and 5V or 3V3. Two backends (Settings): "
    "stock ESP32 Marauder firmware (default; Remote ID needs v1.18+), or the Burned "
    "companion firmware (richer BLE detail). Use an ESP32, ESP32-S3, C3, "
    "C5 or C6 for Bluetooth LE + Wi-Fi. The official Wi-Fi devboard (ESP32-S2) has no "
    "Bluetooth, so only Wi-Fi detections work. Pick the UART in Settings, or use the Demo "
    "backend to try the app with no hardware. Close the Marauder app first: it holds the UART.\n"
    "\n"
    "RECEIVE-ONLY\n"
    "Wi-Fi is promiscuous receive only. No deauth, no probes, no connecting, no spoofing, "
    "and no attack commands are ever sent. With the companion firmware BLE scanning is "
    "passive too. The one exception: Marauder's BLE scan is ACTIVE (it sends scan requests "
    "like a phone does). Apart from that, the only data sent is a short allowlist of "
    "listen-only commands from the Flipper to the ESP32 over the wire.\n"
    "\n"
    "DISCLAIMER\n"
    "A match is a clue, not proof. Detections can be wrong or missing, and signal strength "
    "is not distance. This tool is provided as-is for learning; it is not a security "
    "product. Follow local laws, respect other people's privacy, and never use it to stalk "
    "or harass anyone.\n"
    "\n"
    "Hit log file: apps_data/burned/hits.csv (the 100 most recent hits).\n"
    "\n"
    "Signature data: your SD file apps_data/burned/signatures.txt. ALPR entries "
    "derive from eye-spy by SimeonOnSecurity, github.com/simeononsecurity/eye-spy "
    "(Apache-2.0). Inspired by DetecX's SOPHIA wireless "
    "awareness app.\n"
    "\n"
    "License: GPL-3.0-or-later. Free software, no warranty.\n";

void privacy_radar_scene_about_on_enter(void* context) {
    PrApp* app = context;
    text_box_reset(app->text_box);
    text_box_set_font(app->text_box, TextBoxFontText);
    text_box_set_text(app->text_box, about_text);
    text_box_set_focus(app->text_box, TextBoxFocusStart);
    view_dispatcher_switch_to_view(app->view_dispatcher, PrViewTextBox);
}

bool privacy_radar_scene_about_on_event(void* context, SceneManagerEvent event) {
    UNUSED(context);
    UNUSED(event);
    return false;
}

void privacy_radar_scene_about_on_exit(void* context) {
    PrApp* app = context;
    text_box_reset(app->text_box);
}
