/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 T. Corven
 */
#include "../privacy_radar_i.h"

static const char* const backend_names[] = {"Marauder", "Burned FW", "Demo"};
static const char* const uart_names[] = {"Auto", "USART 13,14", "LPUART 15,16"};
static const char* const onoff_names[] = {"Off", "On"};
static const char* const mode_names[] = {"All", "BLE", "WiFi"};
static const char* const rssi_names[] = {"-100", "-90", "-80", "-70", "-60"};
static const char* const conf_names[] = {"Low", "Med", "High"};
static const char* const alert_names[] = {"Off", "Vibro", "Vibro+Sound"};
static const char* const alert_at_names[] = {"Med+", "High"};
static const char* const expire_names[] = {"30 s", "60 s", "2 min", "5 min"};

static const char* const item_labels[PrSetCount] = {
    [PrSetUart] = "UART",
    [PrSetPower] = "5V power",
    [PrSetMode] = "Scan mode",
    [PrSetMinRssi] = "Min RSSI",
    [PrSetMinConf] = "Min confidence",
    [PrSetAlerts] = "Alerts",
    [PrSetAlertAt] = "Alert at",
    [PrSetExpire] = "Expire after",
    [PrSetSafe] = "Safe mode",
    [PrSetLog] = "Session log",
    [PrSetHitLog] = "Hit log",
    [PrSetBackend] = "Backend",
};

static uint8_t rssi_index(int8_t v) {
    for(uint8_t i = 0; i < COUNT_OF(pr_rssi_options); i++) {
        if(pr_rssi_options[i] == v) return i;
    }
    return 0;
}

static uint8_t expire_index(uint16_t v) {
    for(uint8_t i = 0; i < COUNT_OF(pr_expire_options); i++) {
        if(pr_expire_options[i] == v) return i;
    }
    return 2;
}

static void settings_changed(VariableItem* item) {
    PrApp* app = variable_item_get_context(item);
    uint8_t idx = variable_item_get_current_value_index(item);
    PrSettings* s = &app->settings;

    int which = -1;
    for(int i = 0; i < PrSetCount; i++) {
        if(app->set_items[i] == item) {
            which = i;
            break;
        }
    }
    if(which < 0) return;

    const char* text = "";
    pr_lock(app);
    switch(which) {
    case PrSetUart:
        s->uart = idx;
        text = uart_names[idx];
        break;
    case PrSetPower:
        s->otg_5v = idx;
        text = onoff_names[idx];
        break;
    case PrSetMode:
        s->scan_mode = idx;
        text = mode_names[idx];
        break;
    case PrSetMinRssi:
        s->min_rssi = pr_rssi_options[idx];
        text = rssi_names[idx];
        break;
    case PrSetMinConf:
        s->min_conf = PrConfLow + idx;
        text = conf_names[idx];
        break;
    case PrSetAlerts:
        s->alert = idx;
        text = alert_names[idx];
        break;
    case PrSetAlertAt:
        s->alert_at = PrConfMed + idx;
        text = alert_at_names[idx];
        break;
    case PrSetExpire:
        s->expire_s = pr_expire_options[idx];
        text = expire_names[idx];
        break;
    case PrSetSafe:
        s->safe_mode = idx;
        text = onoff_names[idx];
        break;
    case PrSetLog:
        s->csv_log = idx;
        text = onoff_names[idx];
        break;
    case PrSetHitLog:
        s->hit_log = idx;
        text = onoff_names[idx];
        break;
    case PrSetBackend:
        s->backend = idx;
        text = backend_names[idx];
        break;
    default: {
        uint8_t cat = PrCatBodycam + (which - PrSetCatFirst);
        if(idx) {
            s->cat_mask |= (uint8_t)(1u << cat);
        } else {
            s->cat_mask &= (uint8_t)~(1u << cat);
        }
        text = onoff_names[idx];
        break;
    }
    }
    pr_settings_to_filter(s, &app->tracker->filter);
    pr_unlock(app);
    variable_item_set_current_value_text(item, text);
}

static VariableItem* add_item(
    PrApp* app,
    PrSetItem id,
    const char* label,
    uint8_t count,
    uint8_t index,
    const char* const* names) {
    VariableItem* item = variable_item_list_add(app->var_list, label, count, settings_changed, app);
    app->set_items[id] = item;
    variable_item_set_current_value_index(item, index);
    variable_item_set_current_value_text(item, names[index]);
    return item;
}

void privacy_radar_scene_settings_on_enter(void* context) {
    PrApp* app = context;
    const PrSettings* s = &app->settings;
    variable_item_list_reset(app->var_list);
    variable_item_list_set_header(app->var_list, "Settings");

    add_item(app, PrSetBackend, item_labels[PrSetBackend], PrBackendCount, s->backend, backend_names);
    add_item(app, PrSetUart, item_labels[PrSetUart], 3, s->uart, uart_names);
    add_item(app, PrSetPower, item_labels[PrSetPower], 2, s->otg_5v, onoff_names);
    add_item(app, PrSetMode, item_labels[PrSetMode], 3, s->scan_mode, mode_names);
    add_item(app, PrSetMinRssi, item_labels[PrSetMinRssi], 5, rssi_index(s->min_rssi), rssi_names);
    add_item(
        app, PrSetMinConf, item_labels[PrSetMinConf], 3,
        (s->min_conf >= PrConfLow ? s->min_conf - PrConfLow : 0), conf_names);
    add_item(app, PrSetAlerts, item_labels[PrSetAlerts], 3, s->alert, alert_names);
    add_item(
        app, PrSetAlertAt, item_labels[PrSetAlertAt], 2,
        (s->alert_at >= PrConfMed ? s->alert_at - PrConfMed : 1), alert_at_names);
    add_item(
        app, PrSetExpire, item_labels[PrSetExpire], 4, expire_index(s->expire_s), expire_names);
    add_item(app, PrSetSafe, item_labels[PrSetSafe], 2, s->safe_mode, onoff_names);
    add_item(app, PrSetLog, item_labels[PrSetLog], 2, s->csv_log, onoff_names);
    add_item(app, PrSetHitLog, item_labels[PrSetHitLog], 2, s->hit_log, onoff_names);

    static char cat_labels[PrCatCount][20];
    for(uint8_t c = PrCatBodycam; c < PrCatCount; c++) {
        snprintf(cat_labels[c], sizeof(cat_labels[c]), "Detect %s", pr_category_short(c));
        add_item(
            app, PrSetCatFirst + (c - PrCatBodycam), cat_labels[c], 2,
            (s->cat_mask >> c) & 1u, onoff_names);
    }

    variable_item_list_set_selected_item(
        app->var_list, scene_manager_get_scene_state(app->scene_manager, PrSceneIdSettings));
    view_dispatcher_switch_to_view(app->view_dispatcher, PrViewList);
}

bool privacy_radar_scene_settings_on_event(void* context, SceneManagerEvent event) {
    UNUSED(context);
    UNUSED(event);
    return false;
}

void privacy_radar_scene_settings_on_exit(void* context) {
    PrApp* app = context;
    scene_manager_set_scene_state(
        app->scene_manager, PrSceneIdSettings,
        variable_item_list_get_selected_item_index(app->var_list));
    pr_app_apply_filter(app);
    pr_settings_save(app->storage, &app->settings);
    variable_item_list_reset(app->var_list);
    memset(app->set_items, 0, sizeof(app->set_items));
}
