/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 T. Corven
 */
#include "privacy_radar_scene.h"

/* Generate scene on_enter handlers array */
#define ADD_SCENE(prefix, name, id) prefix##_scene_##name##_on_enter,
void (*const privacy_radar_on_enter_handlers[])(void*) = {
#include "privacy_radar_scene_config.h"
};
#undef ADD_SCENE

/* Generate scene on_event handlers array */
#define ADD_SCENE(prefix, name, id) prefix##_scene_##name##_on_event,
bool (*const privacy_radar_on_event_handlers[])(void* context, SceneManagerEvent event) = {
#include "privacy_radar_scene_config.h"
};
#undef ADD_SCENE

/* Generate scene on_exit handlers array */
#define ADD_SCENE(prefix, name, id) prefix##_scene_##name##_on_exit,
void (*const privacy_radar_on_exit_handlers[])(void* context) = {
#include "privacy_radar_scene_config.h"
};
#undef ADD_SCENE

/* Initialize scene handlers configuration structure */
const SceneManagerHandlers privacy_radar_scene_handlers = {
    .on_enter_handlers = privacy_radar_on_enter_handlers,
    .on_event_handlers = privacy_radar_on_event_handlers,
    .on_exit_handlers = privacy_radar_on_exit_handlers,
    .scene_num = PrSceneNum,
};
