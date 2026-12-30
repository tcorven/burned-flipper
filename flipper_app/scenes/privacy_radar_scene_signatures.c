/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 T. Corven
 */
#include "../privacy_radar_i.h"

#define INFO_INDEX 0xFFFFu

static char last_action[24];
static char line_bufs[PrCatCount + 2][40];

static void sig_cb(void* context, uint32_t index) {
    PrApp* app = context;
    if(index == PrEventSigReload || index == PrEventSigRestore) {
        view_dispatcher_send_custom_event(app->view_dispatcher, index);
    }
}

static void sig_build(PrApp* app) {
    uint32_t selected = submenu_get_selected_item(app->submenu);
    submenu_reset(app->submenu);
    submenu_set_header(app->submenu, "Signatures");
    submenu_add_item(app->submenu, "Reload from SD", PrEventSigReload, sig_cb, app);
    submenu_add_item(app->submenu, "Restore defaults", PrEventSigRestore, sig_cb, app);

    snprintf(
        line_bufs[0], sizeof(line_bufs[0]), "Source: %s",
        app->sig_source == PrSigSrcSd      ? "SD file" :
        app->sig_source == PrSigSrcAsset   ? "shipped defaults" :
                                             "NONE loaded");
    submenu_add_item(app->submenu, line_bufs[0], INFO_INDEX, sig_cb, app);
    snprintf(line_bufs[1], sizeof(line_bufs[1]), "Total: %u", (unsigned)app->sigdb.count);
    submenu_add_item(app->submenu, line_bufs[1], INFO_INDEX, sig_cb, app);
    for(uint8_t c = PrCatBodycam; c < PrCatCount; c++) {
        snprintf(
            line_bufs[c + 1], sizeof(line_bufs[c + 1]), "%s: %u", pr_category_name(c),
            (unsigned)pr_sigdb_count(&app->sigdb, c));
        submenu_add_item(app->submenu, line_bufs[c + 1], INFO_INDEX, sig_cb, app);
    }
    if(app->sigdb.count == 0) {
        submenu_add_item(app->submenu, "No signatures: Restore defaults", INFO_INDEX, sig_cb, app);
    }
    if(last_action[0]) submenu_add_item(app->submenu, last_action, INFO_INDEX, sig_cb, app);
    submenu_set_selected_item(app->submenu, selected);
}

void privacy_radar_scene_signatures_on_enter(void* context) {
    PrApp* app = context;
    last_action[0] = '\0';
    sig_build(app);
    view_dispatcher_switch_to_view(app->view_dispatcher, PrViewSubmenu);
}

bool privacy_radar_scene_signatures_on_event(void* context, SceneManagerEvent event) {
    PrApp* app = context;
    if(event.type != SceneManagerEventTypeCustom) return false;
    if(event.event == PrEventSigReload) {
        pr_app_reload_signatures(app);
        snprintf(last_action, sizeof(last_action), "Reloaded.");
        sig_build(app);
        return true;
    }
    if(event.event == PrEventSigRestore) {
        bool ok = pr_storage_restore_default_signatures(app->storage);
        pr_app_reload_signatures(app);
        snprintf(
            last_action, sizeof(last_action), ok ? "Defaults restored." : "Restore failed!");
        sig_build(app);
        return true;
    }
    return false;
}

void privacy_radar_scene_signatures_on_exit(void* context) {
    PrApp* app = context;
    submenu_reset(app->submenu);
}
