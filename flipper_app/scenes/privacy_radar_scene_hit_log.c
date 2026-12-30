/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 T. Corven
 */
#include "../privacy_radar_i.h"

/*
 * Hit log (DESIGN.md section 11): count + last time + file location, Back / Clear buttons.
 * The widget is rebuilt once per second, but only when what it shows has changed (no flicker).
 * Clear -> DialogEx confirmation -> Popup "Log cleared" (1 s) -> back to this view.
 */

typedef enum {
    HitModeWidget,
    HitModeDialog,
    HitModePopup,
} HitMode;

/* Single instance scene: state lives here. */
static FuriTimer* hl_timer = NULL;
static HitMode hl_mode = HitModeWidget;
static uint32_t hl_shown_count = UINT32_MAX;
static char hl_shown_last[17];
static bool hl_shown_on = false;

static void hl_timer_cb(void* context) {
    PrApp* app = context;
    view_dispatcher_send_custom_event(app->view_dispatcher, PrEventHitLogTick);
}

static void hl_button_cb(GuiButtonType result, InputType type, void* context) {
    PrApp* app = context;
    if(type != InputTypeShort) return;
    if(result == GuiButtonTypeLeft) {
        view_dispatcher_send_custom_event(app->view_dispatcher, PrEventHitLogBack);
    } else if(result == GuiButtonTypeRight) {
        view_dispatcher_send_custom_event(app->view_dispatcher, PrEventHitLogClear);
    }
}

static void hl_dialog_cb(DialogExResult result, void* context) {
    PrApp* app = context;
    if(result == DialogExResultRight) {
        view_dispatcher_send_custom_event(app->view_dispatcher, PrEventHitLogClearConfirmed);
    } else if(result == DialogExResultLeft) {
        view_dispatcher_send_custom_event(app->view_dispatcher, PrEventHitLogClearCancelled);
    }
}

static void hl_popup_cb(void* context) {
    PrApp* app = context;
    view_dispatcher_send_custom_event(app->view_dispatcher, PrEventHitLogPopupDone);
}

/* Rebuild the widget if the shown data changed (or `force`). */
static void hl_update(PrApp* app, bool force) {
    char last[17];
    bool on;
    pr_lock(app);
    on = app->settings.hit_log;
    pr_unlock(app);
    uint32_t count = pr_hitlog_count(app->hitlog);
    bool has_last = pr_hitlog_last_time(app->hitlog, last);
    if(!has_last) last[0] = '\0';

    if(!force && on == hl_shown_on && count == hl_shown_count &&
       strcmp(last, hl_shown_last) == 0) {
        return;
    }
    hl_shown_on = on;
    hl_shown_count = count;
    strlcpy(hl_shown_last, last, sizeof(hl_shown_last));

    char line[40];
    Widget* w = app->widget;
    widget_reset(w);

    if(count > 0) {
        snprintf(line, sizeof(line), "Hit log  %lu/%d", (unsigned long)count, PR_HITLOG_MAX);
    } else {
        snprintf(line, sizeof(line), "Hit log");
    }
    widget_add_string_element(w, 0, 0, AlignLeft, AlignTop, FontPrimary, line);

    uint8_t y = 12;
    if(!on) {
        widget_add_string_element(
            w, 0, y, AlignLeft, AlignTop, FontSecondary, "Hit log is off (Settings)");
        y += 10;
    }
    if(count == 0) {
        widget_add_string_element(w, 0, y, AlignLeft, AlignTop, FontSecondary, "Empty");
    } else {
        snprintf(line, sizeof(line), "Last: %s", last);
        widget_add_string_element(w, 0, y, AlignLeft, AlignTop, FontSecondary, line);
    }
    y += 9;
    widget_add_string_element(w, 0, y, AlignLeft, AlignTop, FontSecondary, "File: apps_data/");
    y += 8;
    widget_add_string_element(
        w, 0, y, AlignLeft, AlignTop, FontSecondary, " burned/hits.csv");
    if(on) {
        y += 9;
        widget_add_string_element(
            w, 0, y, AlignLeft, AlignTop, FontSecondary, "Copy it with qFlipper or");
        y += 8;
        widget_add_string_element(
            w, 0, y, AlignLeft, AlignTop, FontSecondary, "lab.flipper.net (File mgr)");
    }

    widget_add_button_element(w, GuiButtonTypeLeft, "Back", hl_button_cb, app);
    if(count > 0) widget_add_button_element(w, GuiButtonTypeRight, "Clear", hl_button_cb, app);
}

static void hl_show_widget(PrApp* app) {
    hl_mode = HitModeWidget;
    hl_update(app, true);
    view_dispatcher_switch_to_view(app->view_dispatcher, PrViewWidget);
    furi_timer_start(hl_timer, furi_ms_to_ticks(1000));
}

void privacy_radar_scene_hit_log_on_enter(void* context) {
    PrApp* app = context;
    hl_timer = furi_timer_alloc(hl_timer_cb, FuriTimerTypePeriodic, app);
    hl_show_widget(app);
}

bool privacy_radar_scene_hit_log_on_event(void* context, SceneManagerEvent event) {
    PrApp* app = context;

    if(event.type == SceneManagerEventTypeBack) {
        if(hl_mode != HitModeWidget) { /* Back in the dialog / popup: return to the log */
            hl_show_widget(app);
            return true;
        }
        return false;
    }
    if(event.type != SceneManagerEventTypeCustom) return false;

    switch(event.event) {
    case PrEventHitLogTick:
    case PrEventRefresh:
        if(hl_mode == HitModeWidget) hl_update(app, false);
        return event.event == PrEventHitLogTick;
    case PrEventHitLogBack:
        scene_manager_previous_scene(app->scene_manager);
        return true;
    case PrEventHitLogClear: {
        uint32_t count = pr_hitlog_count(app->hitlog);
        if(count == 0) return true;
        furi_timer_stop(hl_timer);
        hl_mode = HitModeDialog;
        char text[64];
        snprintf(text, sizeof(text), "Clear all %lu logged hits?\nThis can't be undone.", (unsigned long)count);
        dialog_ex_reset(app->dialog);
        dialog_ex_set_header(app->dialog, "Clear hit log?", 64, 2, AlignCenter, AlignTop);
        dialog_ex_set_text(app->dialog, text, 64, 16, AlignCenter, AlignTop);
        dialog_ex_set_left_button_text(app->dialog, "Cancel");
        dialog_ex_set_right_button_text(app->dialog, "Clear");
        dialog_ex_set_context(app->dialog, app);
        dialog_ex_set_result_callback(app->dialog, hl_dialog_cb);
        view_dispatcher_switch_to_view(app->view_dispatcher, PrViewDialog);
        return true;
    }
    case PrEventHitLogClearCancelled:
        if(hl_mode == HitModeDialog) hl_show_widget(app);
        return true;
    case PrEventHitLogClearConfirmed: {
        if(hl_mode != HitModeDialog) return true;
        bool ok = pr_hitlog_clear(app->hitlog);
        hl_mode = HitModePopup;
        popup_reset(app->popup);
        popup_set_header(
            app->popup, ok ? "Log cleared" : "Clear failed", 64, 26, AlignCenter, AlignCenter);
        if(!ok) popup_set_text(app->popup, "Check the SD card.", 64, 40, AlignCenter, AlignCenter);
        popup_set_callback(app->popup, hl_popup_cb);
        popup_set_context(app->popup, app);
        popup_set_timeout(app->popup, ok ? 1000 : 2000);
        popup_enable_timeout(app->popup);
        view_dispatcher_switch_to_view(app->view_dispatcher, PrViewPopup);
        return true;
    }
    case PrEventHitLogPopupDone:
        if(hl_mode == HitModePopup) hl_show_widget(app);
        return true;
    default:
        return false;
    }
}

void privacy_radar_scene_hit_log_on_exit(void* context) {
    PrApp* app = context;
    if(hl_timer) {
        furi_timer_stop(hl_timer);
        furi_timer_free(hl_timer);
        hl_timer = NULL;
    }
    hl_mode = HitModeWidget;
    hl_shown_count = UINT32_MAX;
    widget_reset(app->widget);
    dialog_ex_reset(app->dialog);
    popup_reset(app->popup);
}
