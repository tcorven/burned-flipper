/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 T. Corven
 */
#include "../privacy_radar_i.h"

typedef enum {
    StartIdxScan,
    StartIdxDetections,
    StartIdxRadio,
    StartIdxHitLog,
    StartIdxSettings,
    StartIdxSignatures,
    StartIdxHow,
    StartIdxAbout,
} StartIdx;

static void start_cb(void* context, uint32_t index) {
    PrApp* app = context;
    switch(index) {
    case StartIdxScan:
        scene_manager_next_scene(app->scene_manager, PrSceneIdScan);
        break;
    case StartIdxDetections:
        scene_manager_next_scene(app->scene_manager, PrSceneIdDetections);
        break;
    case StartIdxRadio:
        scene_manager_next_scene(app->scene_manager, PrSceneIdRadioStatus);
        break;
    case StartIdxHitLog:
        scene_manager_next_scene(app->scene_manager, PrSceneIdHitLog);
        break;
    case StartIdxSettings:
        scene_manager_next_scene(app->scene_manager, PrSceneIdSettings);
        break;
    case StartIdxSignatures:
        scene_manager_next_scene(app->scene_manager, PrSceneIdSignatures);
        break;
    case StartIdxHow:
        scene_manager_next_scene(app->scene_manager, PrSceneIdHowItWorks);
        break;
    case StartIdxAbout:
        scene_manager_next_scene(app->scene_manager, PrSceneIdAbout);
        break;
    }
}

void privacy_radar_scene_start_on_enter(void* context) {
    PrApp* app = context;
    submenu_reset(app->submenu);
    submenu_set_header(app->submenu, "Burned");
    submenu_add_item(app->submenu, "Start scan", StartIdxScan, start_cb, app);
    submenu_add_item(app->submenu, "Detections", StartIdxDetections, start_cb, app);
    submenu_add_item(app->submenu, "Radio status", StartIdxRadio, start_cb, app);
    submenu_add_item(app->submenu, "Hit log", StartIdxHitLog, start_cb, app);
    submenu_add_item(app->submenu, "Settings", StartIdxSettings, start_cb, app);
    submenu_add_item(app->submenu, "Signatures", StartIdxSignatures, start_cb, app);
    submenu_add_item(app->submenu, "How it works", StartIdxHow, start_cb, app);
    submenu_add_item(app->submenu, "About", StartIdxAbout, start_cb, app);
    submenu_set_selected_item(
        app->submenu, scene_manager_get_scene_state(app->scene_manager, PrSceneIdStart));
    view_dispatcher_switch_to_view(app->view_dispatcher, PrViewSubmenu);
}

bool privacy_radar_scene_start_on_event(void* context, SceneManagerEvent event) {
    UNUSED(context);
    UNUSED(event);
    return false;
}

void privacy_radar_scene_start_on_exit(void* context) {
    PrApp* app = context;
    scene_manager_set_scene_state(
        app->scene_manager, PrSceneIdStart, submenu_get_selected_item(app->submenu));
    submenu_reset(app->submenu);
}
