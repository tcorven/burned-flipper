/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 T. Corven
 */
#pragma once

#include <gui/scene_manager.h>

/* Generate scene id and total number */
#define ADD_SCENE(prefix, name, id) PrSceneId##id,
typedef enum {
#include "privacy_radar_scene_config.h"
    PrSceneNum,
} PrSceneId;
#undef ADD_SCENE

extern const SceneManagerHandlers privacy_radar_scene_handlers;

/* Generate scene on_enter handlers declaration */
#define ADD_SCENE(prefix, name, id) void prefix##_scene_##name##_on_enter(void*);
#include "privacy_radar_scene_config.h"
#undef ADD_SCENE

/* Generate scene on_event handlers declaration */
#define ADD_SCENE(prefix, name, id) \
    bool prefix##_scene_##name##_on_event(void* context, SceneManagerEvent event);
#include "privacy_radar_scene_config.h"
#undef ADD_SCENE

/* Generate scene on_exit handlers declaration */
#define ADD_SCENE(prefix, name, id) void prefix##_scene_##name##_on_exit(void* context);
#include "privacy_radar_scene_config.h"
#undef ADD_SCENE
