/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 T. Corven
 */
#include "../privacy_radar_i.h"

#define LABEL_LEN 44
#define NONE_INDEX 0xFFFFu

typedef struct {
    PrDeviceKey key;
    char label[LABEL_LEN];
} DetItem;

static void det_item_cb(void* context, uint32_t index) {
    PrApp* app = context;
    if(index >= app->list_count) return;
    app->selected = app->list_keys[index];
    scene_manager_next_scene(app->scene_manager, PrSceneIdDetail);
}

static uint32_t fnv_update(uint32_t h, const char* s) {
    while(*s) {
        h ^= (uint8_t)*s++;
        h *= 16777619u;
    }
    return h;
}

/* Rebuild the submenu, restoring the cursor to `selected`. */
static void det_rebuild(PrApp* app, bool force, uint32_t selected) {
    DetItem* items = malloc(sizeof(DetItem) * PR_MAX_DEVICES);
    const PrDevice* sorted[PR_MAX_DEVICES];
    size_t count = 0;
    uint32_t hash = 2166136261u;

    pr_lock(app);
    count = pr_tracker_sorted(app->tracker, sorted, PR_MAX_DEVICES);
    for(size_t i = 0; i < count; i++) {
        const PrDevice* d = sorted[i];
        memcpy(items[i].key.mac, d->mac, PR_MAC_LEN);
        items[i].key.source = d->source;
        char rs[8] = "--";
        if(d->rssi_known) snprintf(rs, sizeof(rs), "%d", (int)d->rssi_last);
        snprintf(
            items[i].label, LABEL_LEN, "[%.4s] %s %s", pr_category_short(d->category), d->label,
            rs);
        hash = fnv_update(hash, items[i].label);
    }
    pr_unlock(app);

    if(force || hash != app->list_hash || count != app->list_count) {
        submenu_reset(app->submenu);
        submenu_set_header(app->submenu, "Detections (clues)");
        for(size_t i = 0; i < count; i++) {
            app->list_keys[i] = items[i].key;
            submenu_add_item(app->submenu, items[i].label, i, det_item_cb, app);
        }
        if(count == 0) {
            submenu_add_item(app->submenu, "(nothing matched yet)", NONE_INDEX, det_item_cb, app);
        } else if(selected < count) {
            submenu_set_selected_item(app->submenu, selected);
        }
        app->list_count = count;
        app->list_hash = hash;
    }
    free(items);
}

void privacy_radar_scene_detections_on_enter(void* context) {
    PrApp* app = context;
    uint32_t saved = scene_manager_get_scene_state(app->scene_manager, PrSceneIdDetections);
    det_rebuild(app, true, saved);
    view_dispatcher_switch_to_view(app->view_dispatcher, PrViewSubmenu);
}

bool privacy_radar_scene_detections_on_event(void* context, SceneManagerEvent event) {
    PrApp* app = context;
    if(event.type == SceneManagerEventTypeCustom && event.event == PrEventRefresh) {
        det_rebuild(app, false, submenu_get_selected_item(app->submenu));
        return true;
    }
    return false;
}

void privacy_radar_scene_detections_on_exit(void* context) {
    PrApp* app = context;
    scene_manager_set_scene_state(
        app->scene_manager, PrSceneIdDetections, submenu_get_selected_item(app->submenu));
    submenu_reset(app->submenu);
}
