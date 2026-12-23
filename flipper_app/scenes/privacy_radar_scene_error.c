/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 T. Corven
 */
#include "../privacy_radar_i.h"

static void error_popup_cb(void* context) {
    PrApp* app = context;
    scene_manager_search_and_switch_to_previous_scene(app->scene_manager, PrSceneIdStart);
}

void privacy_radar_scene_error_on_enter(void* context) {
    PrApp* app = context;
    PrError err;
    pr_lock(app);
    err = app->link.error;
    pr_unlock(app);

    popup_reset(app->popup);
    popup_set_header(app->popup, "Cannot start", 64, 4, AlignCenter, AlignTop);
    if(err == PrErrNoMarauder) {
        popup_set_text(
            app->popup,
            "ESP not found: no reply.\nCheck wiring + UART setting,\nbaud 115200. Close the\nMarauder app (holds UART).",
            64, 18, AlignCenter, AlignTop);
    } else if(err == PrErrUartBusy) {
        popup_set_text(
            app->popup,
            "UART busy: another app or\nservice uses it. Close it or\npick the other UART in\nSettings.",
            64, 18, AlignCenter, AlignTop);
    } else {
        popup_set_text(
            app->popup,
            "ESP32 not found. Check\nwiring (TX<->RX), power and\nthe UART choice in Settings.\nOr try Demo mode.",
            64, 18, AlignCenter, AlignTop);
    }
    popup_set_callback(app->popup, error_popup_cb);
    popup_set_context(app->popup, app);
    popup_disable_timeout(app->popup);
    view_dispatcher_switch_to_view(app->view_dispatcher, PrViewPopup);
}

bool privacy_radar_scene_error_on_event(void* context, SceneManagerEvent event) {
    PrApp* app = context;
    if(event.type == SceneManagerEventTypeBack) {
        scene_manager_search_and_switch_to_previous_scene(app->scene_manager, PrSceneIdStart);
        return true;
    }
    return false;
}

void privacy_radar_scene_error_on_exit(void* context) {
    PrApp* app = context;
    popup_reset(app->popup);
}
