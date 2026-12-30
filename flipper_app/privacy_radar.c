/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 T. Corven
 */
#include "privacy_radar_i.h"

#define TAG "PrApp"

static bool pr_custom_event_cb(void* context, uint32_t event) {
    PrApp* app = context;
    if(event == PrEventRefresh) {
        app->event_flags = app->worker ? pr_worker_take_flags(app->worker) : 0;
    }
    return scene_manager_handle_custom_event(app->scene_manager, event);
}

static bool pr_back_event_cb(void* context) {
    PrApp* app = context;
    return scene_manager_handle_back_event(app->scene_manager);
}

void pr_format_mac(const PrApp* app, const uint8_t mac[PR_MAC_LEN], char out[18]) {
    pr_protocol_format_mac(mac, out);
    if(app->settings.safe_mode) {
        /* AA:BB:CC:xx:xx:xx */
        memcpy(&out[9], "xx:xx:xx", 8);
    }
}

void pr_app_apply_filter(PrApp* app) {
    pr_lock(app);
    pr_settings_to_filter(&app->settings, &app->tracker->filter);
    pr_unlock(app);
}

void pr_app_reload_signatures(PrApp* app) {
    furi_check(app->worker == NULL);
    /* No worker thread exists here (asserted above), so nobody else touches the db and
     * we can do the file I/O without holding the mutex. */
    pr_storage_ensure_signatures(app->storage);
    app->sig_source = pr_storage_load_signatures(app->storage, &app->sigdb);
}

void pr_app_caps_view(PrApp* app, PrCapsView* out) {
    memset(out, 0, sizeof(*out));
    pr_lock(app);
    out->session = app->link.session;
    out->demo = app->link.demo;
    out->marauder = app->link.marauder;
    out->running = app->link.running;
    out->up = app->link.up;
    out->caps = app->link.pcaps;
    out->scan_mode = app->link.session ? app->link.scan_mode : app->settings.scan_mode;
    out->step = app->link.step;
    strlcpy(out->fw, app->link.fw, sizeof(out->fw));
    strlcpy(out->hw, app->link.mrd_hw, sizeof(out->hw));
    strlcpy(out->chip, app->link.chip, sizeof(out->chip));
    pr_unlock(app);
}

void pr_app_scan_start(PrApp* app) {
    if(app->worker) return;

    pr_lock(app);
    pr_tracker_clear(app->tracker);
    pr_settings_to_filter(&app->settings, &app->tracker->filter);
    memset(&app->link, 0, sizeof(app->link));
    app->link.demo = app->settings.backend == PrBackendDemo;
    app->link.marauder = app->settings.backend == PrBackendMarauder;
    app->link.session = true;
    app->link.scan_mode = app->settings.scan_mode;
    bool log = app->settings.csv_log;
    pr_unlock(app);

    if(log && !pr_logger_open(app->logger)) {
        FURI_LOG_W(TAG, "CSV logging unavailable");
    }

    notification_message(app->notifications, &sequence_display_backlight_enforce_on);
    app->worker = pr_worker_alloc(app);
    pr_worker_start(app->worker);
}

void pr_app_scan_stop(PrApp* app) {
    if(!app->worker) return;
    pr_worker_free(app->worker);
    app->worker = NULL;
    pr_logger_close(app->logger);
    pr_hitlog_flush(app->hitlog);
    notification_message(app->notifications, &sequence_display_backlight_enforce_auto);
}

static PrApp* pr_app_alloc(void) {
    PrApp* app = malloc(sizeof(PrApp));
    memset(app, 0, sizeof(PrApp));

    app->mutex = furi_mutex_alloc(FuriMutexTypeNormal);
    app->tracker = malloc(sizeof(PrTracker));
    pr_tracker_init(app->tracker);
    pr_sigdb_init(&app->sigdb, NULL, 0, NULL, 0);
    app->tmp = furi_string_alloc();

    app->gui = furi_record_open(RECORD_GUI);
    app->storage = furi_record_open(RECORD_STORAGE);
    app->notifications = furi_record_open(RECORD_NOTIFICATION);
    app->logger = pr_logger_alloc(app->storage);
    app->hitlog = pr_hitlog_alloc(app->storage);

    app->view_dispatcher = view_dispatcher_alloc();
    app->scene_manager = scene_manager_alloc(&privacy_radar_scene_handlers, app);
    view_dispatcher_set_event_callback_context(app->view_dispatcher, app);
    view_dispatcher_set_custom_event_callback(app->view_dispatcher, pr_custom_event_cb);
    view_dispatcher_set_navigation_event_callback(app->view_dispatcher, pr_back_event_cb);

    app->submenu = submenu_alloc();
    view_dispatcher_add_view(app->view_dispatcher, PrViewSubmenu, submenu_get_view(app->submenu));
    app->var_list = variable_item_list_alloc();
    view_dispatcher_add_view(
        app->view_dispatcher, PrViewList, variable_item_list_get_view(app->var_list));
    app->text_box = text_box_alloc();
    view_dispatcher_add_view(app->view_dispatcher, PrViewTextBox, text_box_get_view(app->text_box));
    app->widget = widget_alloc();
    view_dispatcher_add_view(app->view_dispatcher, PrViewWidget, widget_get_view(app->widget));
    app->popup = popup_alloc();
    view_dispatcher_add_view(app->view_dispatcher, PrViewPopup, popup_get_view(app->popup));
    app->dialog = dialog_ex_alloc();
    view_dispatcher_add_view(app->view_dispatcher, PrViewDialog, dialog_ex_get_view(app->dialog));
    app->radar = pr_radar_view_alloc();
    view_dispatcher_add_view(app->view_dispatcher, PrViewRadar, pr_radar_view_get_view(app->radar));

    return app;
}

static void pr_app_free(PrApp* app) {
    pr_app_scan_stop(app);

    view_dispatcher_remove_view(app->view_dispatcher, PrViewRadar);
    pr_radar_view_free(app->radar);
    view_dispatcher_remove_view(app->view_dispatcher, PrViewDialog);
    dialog_ex_free(app->dialog);
    view_dispatcher_remove_view(app->view_dispatcher, PrViewPopup);
    popup_free(app->popup);
    view_dispatcher_remove_view(app->view_dispatcher, PrViewWidget);
    widget_free(app->widget);
    view_dispatcher_remove_view(app->view_dispatcher, PrViewTextBox);
    text_box_free(app->text_box);
    view_dispatcher_remove_view(app->view_dispatcher, PrViewList);
    variable_item_list_free(app->var_list);
    view_dispatcher_remove_view(app->view_dispatcher, PrViewSubmenu);
    submenu_free(app->submenu);

    scene_manager_free(app->scene_manager);
    view_dispatcher_free(app->view_dispatcher);

    pr_logger_free(app->logger);
    pr_hitlog_free(app->hitlog); /* flushes; the worker is already stopped */
    furi_record_close(RECORD_NOTIFICATION);
    furi_record_close(RECORD_STORAGE);
    furi_record_close(RECORD_GUI);

    furi_string_free(app->tmp);
    pr_storage_free_signatures(&app->sigdb);
    free(app->tracker);
    furi_mutex_free(app->mutex);
    free(app);
}

int32_t privacy_radar_app(void* p) {
    UNUSED(p);
    PrApp* app = pr_app_alloc();

    pr_storage_ensure_dirs(app->storage);
    pr_settings_load(app->storage, &app->settings);
    pr_settings_to_filter(&app->settings, &app->tracker->filter);
    pr_app_reload_signatures(app);

    view_dispatcher_attach_to_gui(app->view_dispatcher, app->gui, ViewDispatcherTypeFullscreen);
    scene_manager_next_scene(app->scene_manager, PrSceneIdStart);
    view_dispatcher_run(app->view_dispatcher);

    pr_app_free(app);
    return 0;
}
