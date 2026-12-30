/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 T. Corven
 */
#include "../privacy_radar_i.h"

static const char how_text[] =
    "HOW BURNED WORKS\n"
    "\n"
    "An ESP32 board listens to Bluetooth LE and Wi-Fi radio broadcasts around "
    "you and sends short text lines to the Flipper. The Flipper compares each line to a list of "
    "known signatures (the file signatures.txt on the SD card, which you can read and edit) and "
    "shows what matched and WHY.\n"
    "\n"
    "WHAT IS COMPARED\n"
    "\n"
    "* OUI: the first 3 bytes of a MAC address. The IEEE assigns them to manufacturers, so "
    "00:25:DF points to Axon. It only means 'made by', not 'is a police camera'.\n"
    "* BLE company ID: a 16-bit number in Bluetooth advertisements that names the "
    "company, e.g. 0x0D53 is Luxottica (Ray-Ban Meta glasses).\n"
    "* Service UUID: a 16-bit number announcing what a BLE device offers, e.g. FFFA is "
    "the drone Remote ID service.\n"
    "* SSID: the Wi-Fi network name. Many cameras, routers and drones use telling default "
    "names such as TELLO-xxxx or IBR900-xxxx.\n"
    "* Vendor IE: an extra vendor-specific field in Wi-Fi beacons. DJI drones and Remote ID "
    "beacons use their own, identified by an OUI.\n"
    "* Remote ID: since 2023 most drones must broadcast an ID and their position, and "
    "often the pilot's position, over BLE or Wi-Fi. A decoded Remote ID is a strong "
    "'drone nearby' sign.\n"
    "\n"
    "CATEGORIES\n"
    "BCAM body cameras, GLAS smart glasses, MDT police-vehicle computers and routers, DRON "
    "drones, HCAM IP and hidden cameras, ALPR license plate readers.\n"
    "\n"
    "CONFIDENCE\n"
    "L = low: generic chip or keyword, many innocent devices match.\n"
    "M = medium: a maker that sells this kind of device, but also others.\n"
    "H = high: an identifier that almost only this kind of device uses.\n"
    "\n"
    "USING MARAUDER\n"
    "The default Backend works with stock ESP32 Marauder firmware. The app types a few "
    "listen-only Marauder commands (stop, info, BLE scan, Meta and Flock filters, Remote ID, "
    "Wi-Fi scan) in a repeating cycle; the top bar shows the step (BLE META FLCK RID WIFI) "
    "and the Marauder version. Nothing else is ever sent.\n"
    "What Marauder can report:\n"
    "* Wi-Fi access points: yes (OUI, SSID, channel, RSSI).\n"
    "* Wi-Fi client stations: yes, but WITHOUT signal strength (shown as --).\n"
    "* BLE: Marauder prints a device NAME instead of its MAC when it has one, so named "
    "devices are matched by name only and OUI rules work only for nameless ones. It cannot "
    "show company IDs or service UUIDs; only its own Meta glasses and Flock filters give a "
    "verdict (shown as Marauder filter 'meta' / 'flock').\n"
    "* Remote ID drones: needs Marauder v1.18 or newer.\n"
    "* DJI DroneID and Wi-Fi vendor IEs: not available (DJI OUIs and SSIDs still work).\n"
    "* Boards without Bluetooth (Wi-Fi devboard, ESP32-S2): Wi-Fi only.\n"
    "BLE scanning in Marauder is ACTIVE: it sends scan requests, like a phone does, so "
    "nearby devices can see them. The Burned companion firmware is fully passive. "
    "Wi-Fi stays listen-only with both.\n"
    "\n"
    "RADIO INDICATORS\n"
    "The top bar shows W (Wi-Fi), B (Bluetooth) and R (Remote ID) of the ESP32: a filled box "
    "means available, a struck-through letter unavailable, a dotted box not known yet, a hollow "
    "box switched off by Scan mode. A category showing n/a cannot be detected with the radios "
    "you have; a corner tick means only some of its rules can match; ? means it is not known "
    "yet. Press Right in the scan view (or pick Radio status in the menu) for details.\n"
    "The Flipper's own Bluetooth cannot replace a missing one: its radio runs a light BLE "
    "stack that is peripheral-only (it can advertise but not listen). Scanning would need a "
    "custom firmware with the full stack, so this app does not try.\n"
    "\n"
    "LIMITS - READ THIS\n"
    "* A match is a clue, not proof. Routers are also used by buses and shops; cameras "
    "are everywhere, usually harmless.\n"
    "* False positives: innocent devices that share an OUI, name or chip.\n"
    "* False negatives: devices that are quiet, not broadcasting, using random addresses, "
    "changed names, or out of range are missed. No match does not mean nothing is there.\n"
    "* Phones and many devices use random (private) MAC addresses, so OUI rules cannot be "
    "applied to them. Locally administered addresses are skipped.\n"
    "* RSSI is signal strength in dBm (closer to 0 is stronger). It is NOT distance: walls, "
    "antennas, orientation and transmit power change it a lot. Use the bar only as a hint "
    "when walking toward a signal.\n"
    "\n"
    "HIT LOG\n"
    "A hit is a device newly detected or upgraded to a stronger match; repeat sightings are not "
    "logged. The last 100 hits are kept in hits.csv on the SD card (Settings: Hit log).\n"
    "SSIDs, names and MACs in a shared log can identify people's devices: use Safe mode before "
    "sharing logs.\n"
    "\n"
    "ETHICS\n"
    "This tool is for learning how many devices around us broadcast. Do not use it to "
    "follow, confront or harass anyone, and respect people's privacy and local law. "
    "Turn on Safe mode in Settings to hide MAC addresses and drone locations on screen and "
    "in logs.\n";

void privacy_radar_scene_how_it_works_on_enter(void* context) {
    PrApp* app = context;
    text_box_reset(app->text_box);
    text_box_set_font(app->text_box, TextBoxFontText);
    text_box_set_text(app->text_box, how_text);
    text_box_set_focus(app->text_box, TextBoxFocusStart);
    view_dispatcher_switch_to_view(app->view_dispatcher, PrViewTextBox);
}

bool privacy_radar_scene_how_it_works_on_event(void* context, SceneManagerEvent event) {
    UNUSED(context);
    UNUSED(event);
    return false;
}

void privacy_radar_scene_how_it_works_on_exit(void* context) {
    PrApp* app = context;
    text_box_reset(app->text_box);
}
