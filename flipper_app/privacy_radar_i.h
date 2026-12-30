/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 T. Corven
 */
#pragma once

#include <furi.h>
#include <gui/gui.h>
#include <gui/view_dispatcher.h>
#include <gui/scene_manager.h>
#include <gui/modules/submenu.h>
#include <gui/modules/variable_item_list.h>
#include <gui/modules/text_box.h>
#include <gui/modules/widget.h>
#include <gui/modules/popup.h>
#include <gui/modules/dialog_ex.h>
#include <notification/notification_messages.h>
#include <storage/storage.h>

#include "core/pr_protocol.h"
#include "core/pr_marauder.h"
#include "core/pr_caps.h"
#include "core/pr_signatures.h"
#include "core/pr_tracker.h"
#include "helpers/pr_settings.h"
#include "helpers/pr_storage.h"
#include "helpers/pr_logger.h"
#include "helpers/pr_hitlog.h"
#include "helpers/pr_worker.h"
#include "views/pr_radar_view.h"
#include "scenes/privacy_radar_scene.h"

#define PR_APP_VERSION      "1.0"
#define PR_LINK_TIMEOUT_MS  5000
/* Marauder prints nothing while a scan finds nothing: once its banner was seen the link
 * stays "up" for longer. */
#define PR_LINK_TIMEOUT_MRD_MS    15000
/* No line at all this long after start (Marauder backend): report "ESP not found". */
#define PR_MRD_NO_REPLY_MS        10000

typedef enum {
    PrErrNone = 0,
    PrErrUartBusy,
    PrErrNoMarauder, /* Marauder backend: no line received within PR_MRD_NO_REPLY_MS */
    PrErrOther,
} PrError;

typedef struct {
    bool demo;
    bool marauder; /* Marauder backend active */
    PrMrdStep step; /* Marauder: current scan step (PrMrdStepNone while idle) */
    bool running; /* worker thread active */
    bool up; /* valid line within the last PR_LINK_TIMEOUT_MS */
    bool hello; /* HELLO received */
    bool has_rx;
    uint32_t last_rx_tick;
    char fw[12];
    char chip[12];
    char caps[8];
    uint32_t uptime_s;
    uint32_t ble_seen;
    uint32_t wifi_seen;
    uint32_t dropped;
    uint32_t lines_ok;
    uint32_t lines_bad;
    PrError error;
    /* radio availability (DESIGN.md section 10); kept after the scan stops */
    bool session; /* a scan was started since the app launched */
    uint8_t scan_mode; /* PrScanMode of that session */
    PrCaps pcaps;
    char mrd_hw[24]; /* Marauder "Hardware:" value */
    bool bt_notice; /* BLE just became known-unavailable: scan view shows a one-time footer */
} PrLinkState;

typedef enum {
    PrEventRefresh = 1, /* worker pending flags are available */
    PrEventOpenDetections,
    PrEventOpenRadioStatus,
    PrEventSigReload,
    PrEventSigRestore,
    PrEventHitLogTick, /* hit log scene: 1 s timer */
    PrEventHitLogClear, /* hit log scene: Clear button */
    PrEventHitLogBack, /* hit log scene: Back button */
    PrEventHitLogClearConfirmed,
    PrEventHitLogClearCancelled,
    PrEventHitLogPopupDone,
} PrCustomEvent;

typedef struct {
    uint8_t mac[PR_MAC_LEN];
    PrSource source;
} PrDeviceKey;

typedef enum {
    PrViewSubmenu,
    PrViewList,
    PrViewTextBox,
    PrViewWidget,
    PrViewPopup,
    PrViewDialog,
    PrViewRadar,
} PrViewId;

/* Settings list item indices (settings scene). */
typedef enum {
    PrSetBackend,
    PrSetUart,
    PrSetPower,
    PrSetMode,
    PrSetMinRssi,
    PrSetMinConf,
    PrSetAlerts,
    PrSetAlertAt,
    PrSetExpire,
    PrSetSafe,
    PrSetLog,
    PrSetHitLog,
    PrSetCatFirst,
    PrSetCount = PrSetCatFirst + (PrCatCount - 1),
} PrSetItem;

struct PrApp {
    Gui* gui;
    ViewDispatcher* view_dispatcher;
    SceneManager* scene_manager;
    NotificationApp* notifications;
    Storage* storage;

    Submenu* submenu;
    VariableItemList* var_list;
    TextBox* text_box;
    Widget* widget;
    Popup* popup;
    DialogEx* dialog;
    PrRadarView* radar;

    FuriMutex* mutex; /* guards tracker, sigdb(read), link, settings */
    PrTracker* tracker;
    PrSignatureDb sigdb;
    PrSigSource sig_source; /* where the loaded signatures came from */
    PrSettings settings;
    PrLinkState link;

    PrWorker* worker;
    PrLogger* logger;
    PrHitLog* hitlog; /* rolling hits.csv; outlives the worker */

    /* detections list: keys of the items currently shown */
    PrDeviceKey list_keys[PR_MAX_DEVICES];
    size_t list_count;
    uint32_t list_hash;
    PrDeviceKey selected;
    uint32_t event_flags; /* PR_FLAG_* taken for the event being dispatched */

    VariableItem* set_items[PrSetCount];
    char text_buf[800];
    FuriString* tmp;
};

/* Lock helpers */
static inline void pr_lock(PrApp* app) {
    furi_check(furi_mutex_acquire(app->mutex, FuriWaitForever) == FuriStatusOk);
}
static inline void pr_unlock(PrApp* app) {
    furi_check(furi_mutex_release(app->mutex) == FuriStatusOk);
}

/* Start / stop the scan (worker + logger). Both safe to call repeatedly. */
void pr_app_scan_start(PrApp* app);
void pr_app_scan_stop(PrApp* app);
/* (Re)load signatures from SD (or built-ins). Only call while no scan runs. */
void pr_app_reload_signatures(PrApp* app);
/* Copy settings -> tracker filter (takes the mutex). */
void pr_app_apply_filter(PrApp* app);

/*
 * Consistent copy of the radio-availability state (takes the mutex briefly).
 * `scan_mode` is the session's mode when a session exists, else the current setting.
 */
typedef struct {
    bool session, demo, marauder, running, up;
    PrCaps caps;
    uint8_t scan_mode;
    uint32_t step;
    char fw[12];
    char hw[24];
    char chip[12];
} PrCapsView;
void pr_app_caps_view(PrApp* app, PrCapsView* out);

/* Formatting helpers shared by scenes (privacy_radar.c). */
void pr_format_mac(const PrApp* app, const uint8_t mac[PR_MAC_LEN], char out[18]);
