/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 T. Corven
 */
#include "pr_radar_view.h"

#include <furi.h>
#include <gui/elements.h>

#define SWEEP_STEPS 16

typedef struct {
    PrRadarSnapshot snap;
    uint8_t sweep;
} PrRadarModel;

struct PrRadarView {
    View* view;
    FuriTimer* timer;
    PrRadarViewOkCallback ok_cb;
    void* ok_ctx;
    PrRadarViewRightCallback right_cb;
    void* right_ctx;
};

/* unit vector * 4 (px) for 16 steps around the circle, clockwise from 12 o'clock */
static const int8_t sweep_dx[SWEEP_STEPS] = {0, 2, 3, 4, 4, 4, 3, 2, 0, -2, -3, -4, -4, -4, -3, -2};
static const int8_t sweep_dy[SWEEP_STEPS] = {-4, -4, -3, -2, 0, 2, 3, 4, 4, 4, 3, 2, 0, -2, -3, -4};

static const char conf_letter[] = {'-', 'L', 'M', 'H'};

static void draw_rssi_bar(Canvas* canvas, uint8_t x, uint8_t base_y, int8_t rssi, bool known) {
    static const int8_t thresholds[5] = {-90, -80, -70, -60, -50};
    for(uint8_t i = 0; i < 5; i++) {
        uint8_t h = 2 + i * 2;
        bool on = known && rssi >= thresholds[i];
        if(on) {
            canvas_draw_box(canvas, x + i * 3, base_y - h + 1, 2, h);
        } else {
            canvas_draw_box(canvas, x + i * 3, base_y, 2, 1);
        }
    }
}

/*
 * 9x9 radio indicator: available = inverted box; unavailable = letter with a diagonal
 * strike; unknown = dotted box; off by setting = hollow box.
 */
static void draw_radio_indicator(Canvas* canvas, uint8_t x, uint8_t y, char letter, PrCapState st) {
    char t[2] = {letter, '\0'};
    canvas_set_color(canvas, ColorBlack);
    if(st == PrCapStateYes) {
        canvas_draw_box(canvas, x, y, 9, 9);
        canvas_set_color(canvas, ColorWhite);
    } else if(st == PrCapStateOff) {
        canvas_draw_frame(canvas, x, y, 9, 9);
    } else if(st == PrCapStateUnknown) {
        for(uint8_t i = 0; i < 9; i += 2) {
            canvas_draw_dot(canvas, x + i, y);
            canvas_draw_dot(canvas, x + i, y + 8);
            canvas_draw_dot(canvas, x, y + i);
            canvas_draw_dot(canvas, x + 8, y + i);
        }
    }
    canvas_set_font(canvas, FontSecondary);
    canvas_draw_str_aligned(canvas, x + 4, y + 5, AlignCenter, AlignCenter, t);
    canvas_set_color(canvas, ColorBlack);
    if(st == PrCapStateNo) {
        canvas_draw_line(canvas, x, y + 8, x + 8, y);
    }
}

static void pr_radar_draw(Canvas* canvas, void* _model) {
    PrRadarModel* m = _model;
    const PrRadarSnapshot* s = &m->snap;
    canvas_clear(canvas);
    canvas_set_color(canvas, ColorBlack);
    canvas_set_font(canvas, FontSecondary);

    /* header: sweep glyph, W/B/R radio indicators, scan step, link text */
    canvas_draw_circle(canvas, 5, 5, 4);
    canvas_draw_line(canvas, 5, 5, 5 + sweep_dx[m->sweep % SWEEP_STEPS], 5 + sweep_dy[m->sweep % SWEEP_STEPS]);
    static const char radio_letter[3] = {'W', 'B', 'R'};
    for(uint8_t i = 0; i < 3; i++) {
        draw_radio_indicator(canvas, 13 + i * 10, 1, radio_letter[i], (PrCapState)s->radio[i]);
    }
    canvas_set_color(canvas, ColorBlack);
    canvas_set_font(canvas, FontSecondary);

    const char* link = s->link_text;
    uint16_t lw = canvas_string_width(canvas, link);
    canvas_draw_str(canvas, 128 - lw, 8, link);
    uint16_t free_right = 128 - lw - 2; /* header content must end before this x */
    if(s->safe) {
        canvas_draw_str(canvas, free_right - 5, 8, "*");
        free_right -= 7;
    }
    if(s->step_text[0]) {
        uint16_t sw = canvas_string_width(canvas, s->step_text);
        if(45 + sw + 4 <= free_right) {
            canvas_draw_rframe(canvas, 45, 1, sw + 4, 9, 1);
            canvas_draw_str(canvas, 47, 8, s->step_text);
        }
    } else if(45 + canvas_string_width(canvas, "Burned") <= free_right) {
        canvas_draw_str(canvas, 45, 8, "Burned");
    }
    canvas_draw_line(canvas, 0, 10, 127, 10);

    /* six category boxes, 3 x 2 */
    for(uint8_t i = 0; i < PrCatCount - 1; i++) {
        PrCategory cat = (PrCategory)(i + 1);
        uint8_t col = i % 3;
        uint8_t row = i / 3;
        uint8_t x = 2 + col * 42;
        uint8_t y = 13 + row * 17;
        uint8_t w = 40;
        uint8_t h = 15;
        uint8_t cnt = s->counts[cat];
        bool na = s->cover[cat] == PrCoverNone;
        bool partial = s->cover[cat] == PrCoverPartial;
        bool unsure = s->uncertain[cat] && !na;
        bool inverted = cnt > 0 && !na;
        const char* name = pr_category_short(cat);
        char text[16];

        if(inverted) {
            canvas_draw_rbox(canvas, x, y, w, h, 2);
            canvas_set_color(canvas, ColorWhite);
        } else {
            canvas_draw_rframe(canvas, x, y, w, h, 2);
        }
        if(partial) {
            /* small corner tick, top right inside the box */
            canvas_draw_line(canvas, x + w - 6, y + 2, x + w - 3, y + 2);
            canvas_draw_line(canvas, x + w - 3, y + 2, x + w - 3, y + 4);
        }
        if(na) {
            snprintf(text, sizeof(text), "%s n/a", name);
        } else {
            snprintf(text, sizeof(text), "%s %u%s", name, cnt, unsure ? "?" : "");
        }
        if(canvas_string_width(canvas, text) <= w - 1) {
            canvas_draw_str_aligned(canvas, x + w / 2, y + h / 2 + 1, AlignCenter, AlignCenter, text);
        } else {
            /* does not fit in the normal font: small font, name left, value right */
            canvas_set_font(canvas, FontBatteryPercent);
            if(na) {
                snprintf(text, sizeof(text), "n/a");
            } else {
                snprintf(text, sizeof(text), "%u%s", cnt, unsure ? "?" : "");
            }
            canvas_draw_str_aligned(canvas, x + 2, y + h / 2 + 1, AlignLeft, AlignCenter, name);
            canvas_draw_str_aligned(canvas, x + w - 2, y + h / 2 + 1, AlignRight, AlignCenter, text);
            canvas_set_font(canvas, FontSecondary);
        }
        canvas_set_color(canvas, ColorBlack);
    }

    if(s->footer == PrFooterNothing) {
        canvas_draw_str(canvas, 0, 55, "Nothing to scan -");
        canvas_draw_str(canvas, 0, 63, "see Radio status");
        return;
    }

    /* top detection */
    if(s->has_top) {
        char line[40];
        snprintf(
            line, sizeof(line), "%c %.16s", conf_letter[s->top_conf & 3], s->top_label);
        canvas_draw_str(canvas, 0, 55, line);
        char rs[8];
        if(s->top_rssi_known) {
            snprintf(rs, sizeof(rs), "%d", (int)s->top_rssi);
        } else {
            strlcpy(rs, "--", sizeof(rs));
        }
        canvas_draw_str_aligned(canvas, 108, 55, AlignRight, AlignBottom, rs);
        draw_rssi_bar(canvas, 111, 54, s->top_rssi, s->top_rssi_known);
    } else {
        canvas_draw_str(canvas, 0, 55, s->link_up ? "Listening... no matches" : "Waiting for ESP32...");
    }

    /* counters, or the one-time notice */
    if(s->footer == PrFooterNoBt) {
        canvas_draw_str(canvas, 0, 63, "No BT on ESP32: Wi-Fi only");
    } else {
        char info[40];
        snprintf(
            info, sizeof(info), "rx %lu hit %lu  OK=list", (unsigned long)s->msgs_total,
            (unsigned long)s->msgs_matched);
        canvas_draw_str(canvas, 0, 63, info);
    }
}

static bool pr_radar_input(InputEvent* event, void* context) {
    PrRadarView* radar = context;
    if(event->type == InputTypeShort && event->key == InputKeyOk) {
        if(radar->ok_cb) radar->ok_cb(radar->ok_ctx);
        return true;
    }
    if(event->type == InputTypeShort && event->key == InputKeyRight) {
        if(radar->right_cb) radar->right_cb(radar->right_ctx);
        return true;
    }
    return false;
}

static void pr_radar_timer_cb(void* context) {
    PrRadarView* radar = context;
    with_view_model(
        radar->view, PrRadarModel * model, { model->sweep = (model->sweep + 1) % SWEEP_STEPS; }, true);
}

static void pr_radar_enter(void* context) {
    PrRadarView* radar = context;
    furi_timer_start(radar->timer, furi_ms_to_ticks(125));
}

static void pr_radar_exit(void* context) {
    PrRadarView* radar = context;
    furi_timer_stop(radar->timer);
}

PrRadarView* pr_radar_view_alloc(void) {
    PrRadarView* radar = malloc(sizeof(PrRadarView));
    memset(radar, 0, sizeof(PrRadarView));
    radar->view = view_alloc();
    view_set_context(radar->view, radar);
    view_allocate_model(radar->view, ViewModelTypeLocking, sizeof(PrRadarModel));
    view_set_draw_callback(radar->view, pr_radar_draw);
    view_set_input_callback(radar->view, pr_radar_input);
    view_set_enter_callback(radar->view, pr_radar_enter);
    view_set_exit_callback(radar->view, pr_radar_exit);
    radar->timer = furi_timer_alloc(pr_radar_timer_cb, FuriTimerTypePeriodic, radar);
    return radar;
}

void pr_radar_view_free(PrRadarView* radar) {
    furi_check(radar);
    furi_timer_stop(radar->timer);
    furi_timer_free(radar->timer);
    view_free(radar->view);
    free(radar);
}

View* pr_radar_view_get_view(PrRadarView* radar) {
    return radar->view;
}

void pr_radar_view_set_ok_callback(PrRadarView* radar, PrRadarViewOkCallback cb, void* context) {
    radar->ok_cb = cb;
    radar->ok_ctx = context;
}

void pr_radar_view_set_right_callback(PrRadarView* radar, PrRadarViewRightCallback cb, void* context) {
    radar->right_cb = cb;
    radar->right_ctx = context;
}

void pr_radar_view_set_snapshot(PrRadarView* radar, const PrRadarSnapshot* snap) {
    with_view_model(radar->view, PrRadarModel * model, { model->snap = *snap; }, true);
}
