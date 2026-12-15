/*
 * boot_sniffer.c - Boot Sniffer for Flipper32 (ESP32-S3).
 *
 * Shows which nearby 2.4 GHz Wi-Fi networks are immune to deauth attacks
 * (immune iff PMF Required, MFPR == 1), plus other weak settings.
 *
 * Port of Boot Sniffer 2.4, Copyright (c) 2026 Anthony Lee, MIT License
 * (see LICENSE). The original Flipper Zero app needed a separate ESP32-S2
 * devboard on the GPIO UART. The S3 is the Wi-Fi chip here, so the devboard
 * firmware's beacon parser runs on-device (pmf_engine.c) and this file
 * keeps the original screens with the UART transport replaced by the
 * on-device radio (pmf_radio.c).
 *
 * Detection only: it never attacks, deauths or joins a network.
 */
#include <furi.h>
#include <gui/gui.h>
#include <gui/view_dispatcher.h>
#include <gui/modules/submenu.h>
#include <gui/modules/text_box.h>
#include <gui/canvas.h>
#include <string.h>

#include "pmf_logic.h"
#include "pmf_engine.h"
#include "pmf_radio.h"

#define PMF_SCAN_SECONDS 15
#define PMF_INFO_TEXT_SIZE 1200

#define TAG "BootSniffer"

/* ------------------------------------------------------------------ */
/* Views / events                                                      */
/* ------------------------------------------------------------------ */

typedef enum {
    PmfViewMainMenu,
    PmfViewScan,
    PmfViewResults,
    PmfViewInfo,
} PmfView;

typedef enum {
    PmfEventScanDone,
    PmfEventScanError,
} PmfEvent;

typedef enum {
    PmfWorkerIdle,
    PmfWorkerStartScan,
    PmfWorkerExit,
} PmfWorkerCmd;

typedef enum {
    PmfRowHeaderExploitable,
    PmfRowHeaderProtect,
    PmfRowHeaderAll,
    PmfRowAp,
    PmfRowAllAps,
} PmfRowKind;

typedef struct {
    uint8_t kind;
    uint8_t ap_index; /* valid for PmfRowAp */
} PmfRow;

/* ------------------------------------------------------------------ */
/* App state                                                           */
/* ------------------------------------------------------------------ */

typedef struct {
    Gui* gui;
    ViewDispatcher* view_dispatcher;
    Submenu* submenu;
    TextBox* text_box;
    View* scan_view;
    View* results_view;
    FuriThread* worker_thread;
    PmfRadio* radio;

    PmfAp aps[PMF_MAX_APS];
    uint8_t ap_count;
    uint8_t clean_count;

    PmfRow rows[PMF_MAX_APS + 3];
    uint8_t row_count;
    uint8_t exploitable_count;
    uint8_t protect_count;

    char info_text[PMF_INFO_TEXT_SIZE];
    char error_text[64];

    /* Written by one thread, read by the other; aligned words. */
    volatile uint8_t worker_cmd;
    volatile bool scan_abort;
} PmfAuditApp;

typedef struct {
    uint32_t start_tick;
    uint8_t aps_found;
    uint8_t channel;
    bool starting;
} PmfScanModel;

typedef enum {
    PmfResultsModeFindings, /* grouped EXPLOITABLE / PROTECT BETTER */
    PmfResultsModeAll, /* every AP, with encryption */
} PmfResultsMode;

typedef struct {
    PmfAuditApp* app; /* the draw callback only gets the model */
    uint8_t mode;
    int16_t selected;
    int16_t scroll;
} PmfResultsModel;

/* ------------------------------------------------------------------ */
/* Text helpers                                                        */
/* ------------------------------------------------------------------ */

static void pmf_text_append(char* dst, size_t dst_size, size_t* pos, const char* src) {
    size_t len = strlen(src);
    if(*pos + len >= dst_size) len = dst_size - *pos - 1;
    memcpy(dst + *pos, src, len);
    *pos += len;
    dst[*pos] = '\0';
}

/* Word-wrap `text` into `dst` at `width` columns. */
static void pmf_append_wrapped(
    char* dst,
    size_t dst_size,
    size_t* pos,
    const char* text,
    uint8_t width) {
    size_t line_len = 0;
    const char* p = text;
    while(*p) {
        while(*p == ' ' && line_len == 0) p++;
        if(!*p) break;
        const char* word = p;
        size_t word_len = 0;
        while(p[word_len] && p[word_len] != ' ') word_len++;
        if(line_len > 0 && line_len + 1 + word_len > width) {
            pmf_text_append(dst, dst_size, pos, "\n");
            line_len = 0;
        } else if(line_len > 0) {
            pmf_text_append(dst, dst_size, pos, " ");
            line_len++;
        }
        size_t off = 0;
        while(off < word_len) {
            size_t chunk = word_len - off;
            if(line_len + chunk > width) chunk = width - line_len;
            char tmp[32];
            if(chunk >= sizeof(tmp)) chunk = sizeof(tmp) - 1;
            memcpy(tmp, word + off, chunk);
            tmp[chunk] = '\0';
            pmf_text_append(dst, dst_size, pos, tmp);
            line_len += chunk;
            off += chunk;
            if(off < word_len) {
                pmf_text_append(dst, dst_size, pos, "\n");
                line_len = 0;
            }
        }
        p += word_len;
    }
    pmf_text_append(dst, dst_size, pos, "\n");
}

static const char* pmf_ap_display_name(const PmfAp* ap) {
    return ap->hidden ? ap->bssid : ap->ssid;
}

/* Short form of a finding for the results list, so it fits beside the
 * SSID on a 128 px row. The detail view shows the full wording. */
static const char* pmf_short_label(const char* label) {
    static const struct {
        const char* full;
        const char* brief;
    } map[] = {
        {"Open network", "Open"},
        {"WEP is broken", "WEP"},
        {"Outdated WPA / TKIP", "WPA/TKIP"},
        {"WPS enabled", "WPS on"},
        {"Deauth-vulnerable", "Deauth"},
        {"WPA2 only, PMF required", "WPA2 only"},
        {"Transition mode", "Transition"},
        {"Enhanced Open (OWE)", "OWE"},
        {"WPS advertised but locked or unconfigured", "WPS adv"},
    };
    for(size_t i = 0; i < COUNT_OF(map); i++) {
        if(strcmp(label, map[i].full) == 0) return map[i].brief;
    }
    return label;
}

/* ------------------------------------------------------------------ */
/* Scan worker thread                                                  */
/* ------------------------------------------------------------------ */

static void pmf_scan_error(PmfAuditApp* app, const char* reason) {
    snprintf(app->error_text, sizeof(app->error_text), "%s", reason);
    view_dispatcher_send_custom_event(app->view_dispatcher, PmfEventScanError);
}

static bool pmf_worker_should_stop(PmfAuditApp* app) {
    return app->scan_abort || app->worker_cmd == PmfWorkerExit;
}

static int32_t pmf_worker_thread(void* context) {
    PmfAuditApp* app = context;

    while(true) {
        if(app->worker_cmd == PmfWorkerExit) break;
        if(app->worker_cmd != PmfWorkerStartScan) {
            furi_delay_ms(50);
            continue;
        }
        app->worker_cmd = PmfWorkerIdle;
        app->scan_abort = false;
        app->ap_count = 0;
        app->clean_count = 0;

        with_view_model(
            app->scan_view,
            PmfScanModel * model,
            {
                model->starting = true;
                model->aps_found = 0;
                model->channel = 0;
                model->start_tick = furi_get_tick();
            },
            true);

        if(app->radio == NULL) {
            pmf_scan_error(app, "Not enough memory");
            continue;
        }
        if(!pmf_radio_start(app->radio)) {
            pmf_scan_error(app, pmf_radio_error(app->radio));
            continue;
        }

        uint8_t first, count;
        pmf_radio_channels(app->radio, &first, &count);
        uint32_t dwell_ms = (PMF_SCAN_SECONDS * 1000u) / count;
        uint8_t hopped = 0;

        with_view_model(
            app->scan_view,
            PmfScanModel * model,
            {
                model->starting = false;
                model->start_tick = furi_get_tick();
            },
            true);

        /* Dwell on each channel in 100 ms slices so Back stops promptly. */
        for(uint8_t i = 0; i < count && !pmf_worker_should_stop(app); i++) {
            uint8_t ch = (uint8_t)(first + i);
            if(!pmf_radio_set_channel(app->radio, ch)) continue;
            hopped++;
            for(uint32_t waited = 0; waited < dwell_ms && !pmf_worker_should_stop(app);
                waited += 100) {
                furi_delay_ms(100);
                uint32_t found = pmf_radio_found(app->radio);
                with_view_model(
                    app->scan_view,
                    PmfScanModel * model,
                    {
                        model->aps_found = (uint8_t)(found > 255 ? 255 : found);
                        model->channel = ch;
                    },
                    true);
            }
        }

        pmf_radio_stop(app->radio);
        if(app->worker_cmd == PmfWorkerExit) break;

        if(hopped == 0) {
            pmf_scan_error(app, "Radio refused every channel");
            continue;
        }

        /* The radio has drained: the engine is stable to read. */
        const PmfEngine* engine = pmf_radio_engine(app->radio);
        for(int i = 0; i < PMF_MAX_APS && app->ap_count < PMF_MAX_APS; i++) {
            if(!engine->aps[i].used) continue;
            pmf_engine_to_ap(&engine->aps[i], &app->aps[app->ap_count++]);
        }

        /* Strongest first (insertion sort: at most 64 entries). */
        for(uint8_t i = 1; i < app->ap_count; i++) {
            PmfAp tmp = app->aps[i];
            uint8_t j = i;
            while(j > 0 && app->aps[j - 1].rssi < tmp.rssi) {
                app->aps[j] = app->aps[j - 1];
                j--;
            }
            app->aps[j] = tmp;
        }
        app->clean_count = 0;
        for(uint8_t i = 0; i < app->ap_count; i++) {
            if(pmf_is_clean(&app->aps[i])) app->clean_count++;
        }

        view_dispatcher_send_custom_event(app->view_dispatcher, PmfEventScanDone);
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Scan view                                                           */
/* ------------------------------------------------------------------ */

static void pmf_scan_draw(Canvas* canvas, void* context) {
    PmfScanModel* model = context;
    char buf[32];
    canvas_clear(canvas);
    canvas_set_font(canvas, FontPrimary);
    canvas_draw_str(canvas, 2, 10, "Scanning...");
    canvas_set_font(canvas, FontSecondary);
    if(model->starting) {
        canvas_draw_str(canvas, 2, 22, "Starting radio...");
    } else {
        uint32_t elapsed = (furi_get_tick() - model->start_tick) / 1000;
        if(elapsed > PMF_SCAN_SECONDS) elapsed = PMF_SCAN_SECONDS;
        if(model->channel) {
            snprintf(buf, sizeof(buf), "Listening, ch %u", model->channel);
        } else {
            snprintf(buf, sizeof(buf), "Listening");
        }
        canvas_draw_str(canvas, 2, 22, buf);
        snprintf(
            buf, sizeof(buf), "Elapsed %lu s / %d s", (unsigned long)elapsed, PMF_SCAN_SECONDS);
        canvas_draw_str(canvas, 2, 32, buf);
        canvas_draw_frame(canvas, 2, 46, 124, 7);
        uint8_t fill = (uint8_t)(elapsed * 122 / PMF_SCAN_SECONDS);
        if(fill > 0) canvas_draw_box(canvas, 3, 47, fill, 5);
    }
    snprintf(buf, sizeof(buf), "APs found: %u", model->aps_found);
    canvas_draw_str(canvas, 2, 42, buf);
    canvas_draw_str(canvas, 2, 61, "Back: stop");
}

static bool pmf_scan_input(InputEvent* event, void* context) {
    PmfAuditApp* app = context;
    if(event->type == InputTypeShort && event->key == InputKeyBack) {
        /* Stop early: the worker gives the radio back and shows what it
         * found so far. */
        app->scan_abort = true;
        return true;
    }
    return false;
}

static uint32_t pmf_scan_previous(void* context) {
    (void)context;
    return PmfViewMainMenu;
}

/* ------------------------------------------------------------------ */
/* Results view                                                        */
/* ------------------------------------------------------------------ */

static void pmf_results_rebuild(PmfAuditApp* app, uint8_t mode) {
    app->row_count = 0;
    app->exploitable_count = 0;
    app->protect_count = 0;

    if(mode == PmfResultsModeFindings) {
        for(uint8_t i = 0; i < app->ap_count; i++) {
            if(app->aps[i].exploitable_count > 0)
                app->exploitable_count++;
            else if(app->aps[i].finding_count > 0)
                app->protect_count++;
        }
        if(app->exploitable_count > 0) {
            app->rows[app->row_count++] = (PmfRow){.kind = PmfRowHeaderExploitable};
            for(uint8_t i = 0; i < app->ap_count; i++) {
                if(app->aps[i].exploitable_count > 0) {
                    app->rows[app->row_count++] = (PmfRow){.kind = PmfRowAp, .ap_index = i};
                }
            }
        }
        if(app->protect_count > 0) {
            app->rows[app->row_count++] = (PmfRow){.kind = PmfRowHeaderProtect};
            for(uint8_t i = 0; i < app->ap_count; i++) {
                if(app->aps[i].exploitable_count == 0 && app->aps[i].finding_count > 0) {
                    app->rows[app->row_count++] = (PmfRow){.kind = PmfRowAp, .ap_index = i};
                }
            }
        }
        app->rows[app->row_count++] = (PmfRow){.kind = PmfRowAllAps};
    } else {
        app->rows[app->row_count++] = (PmfRow){.kind = PmfRowHeaderAll};
        for(uint8_t i = 0; i < app->ap_count; i++) {
            app->rows[app->row_count++] = (PmfRow){.kind = PmfRowAp, .ap_index = i};
        }
    }
}

static bool pmf_row_selectable(const PmfRow* row) {
    return row->kind == PmfRowAp || row->kind == PmfRowAllAps;
}

static void pmf_results_move_selection(PmfAuditApp* app, int8_t direction) {
    with_view_model(
        app->results_view,
        PmfResultsModel * model,
        {
            int16_t next = model->selected;
            for(uint8_t step = 0; step < app->row_count; step++) {
                next += direction;
                if(next < 0 || next >= app->row_count) break;
                if(pmf_row_selectable(&app->rows[next])) {
                    model->selected = next;
                    break;
                }
            }
            /* Keep the selection on screen (4 visible rows). Scrolling up
             * also reveals a section header above the first AP. */
            if(model->selected < model->scroll) model->scroll = model->selected;
            if(model->selected > model->scroll + 3) model->scroll = model->selected - 3;
            if(model->selected > 0 && model->scroll == model->selected &&
               !pmf_row_selectable(&app->rows[model->selected - 1])) {
                model->scroll = model->selected - 1;
            }
            if(model->scroll < 0) model->scroll = 0;
        },
        true);
}

/* Draw `str` left-aligned, cut to fit max_width pixels. */
static void pmf_draw_truncated(Canvas* canvas, int x, int y, const char* str, int max_width) {
    char buf[40];
    size_t len = strlen(str);
    if(len >= sizeof(buf)) len = sizeof(buf) - 1;
    memcpy(buf, str, len);
    buf[len] = '\0';
    while(len > 0 && (int)canvas_string_width(canvas, buf) > max_width) {
        buf[--len] = '\0';
    }
    canvas_draw_str(canvas, x, y, buf);
}

static void pmf_results_draw(Canvas* canvas, void* context) {
    PmfResultsModel* model = context;
    PmfAuditApp* app = model->app;
    canvas_clear(canvas);

    const uint8_t row_h = 13;
    const uint8_t visible_rows = 4;
    for(uint8_t v = 0; v < visible_rows; v++) {
        int16_t idx = model->scroll + v;
        if(idx >= app->row_count) break;
        PmfRow* row = &app->rows[idx];
        uint8_t y = v * row_h;
        bool selected = (idx == model->selected);

        if(row->kind == PmfRowHeaderExploitable || row->kind == PmfRowHeaderProtect ||
           row->kind == PmfRowHeaderAll) {
            canvas_set_color(canvas, ColorBlack);
            canvas_draw_box(canvas, 0, y, 128, row_h - 1);
            canvas_set_color(canvas, ColorWhite);
            canvas_set_font(canvas, FontPrimary);
            char header[32];
            if(row->kind == PmfRowHeaderExploitable) {
                snprintf(header, sizeof(header), "EXPLOITABLE (%u)", app->exploitable_count);
            } else if(row->kind == PmfRowHeaderProtect) {
                snprintf(header, sizeof(header), "PROTECT BETTER (%u)", app->protect_count);
            } else {
                snprintf(header, sizeof(header), "ALL APs (%u)", app->ap_count);
            }
            canvas_draw_str(canvas, 2, y + 10, header);
            canvas_set_color(canvas, ColorBlack);
            continue;
        }

        canvas_set_color(canvas, ColorBlack);
        if(selected) {
            canvas_draw_box(canvas, 0, y, 128, row_h - 1);
            canvas_set_color(canvas, ColorWhite);
        }
        canvas_set_font(canvas, FontSecondary);
        if(row->kind == PmfRowAllAps) {
            char buf[32];
            snprintf(buf, sizeof(buf), "All APs (%u)  >", app->ap_count);
            canvas_draw_str(canvas, 2, y + 10, buf);
        } else {
            /* SSID left, short finding (or encryption) right-aligned.
             * Signed math: a wide label must never wrap the SSID width. */
            const PmfAp* ap = &app->aps[row->ap_index];
            const char* right = (model->mode == PmfResultsModeAll) ?
                                    pmf_enc_to_str(ap->enc) :
                                    pmf_short_label(ap->findings[0].label);
            int right_w = (int)canvas_string_width(canvas, right);
            canvas_draw_str(canvas, 126 - right_w, y + 10, right);
            int max_left = 126 - right_w - 6;
            if(max_left > 2) {
                pmf_draw_truncated(canvas, 2, y + 10, pmf_ap_display_name(ap), max_left);
            }
        }
        canvas_set_color(canvas, ColorBlack);
    }

    canvas_set_color(canvas, ColorBlack);
    canvas_draw_line(canvas, 0, 52, 127, 52);
    canvas_set_font(canvas, FontSecondary);
    char footer[40];
    snprintf(
        footer, sizeof(footer), "%u APs scanned, %u clean", app->ap_count, app->clean_count);
    canvas_draw_str(canvas, 2, 61, footer);
}

/* ------------------------------------------------------------------ */
/* Detail / About / error text                                         */
/* ------------------------------------------------------------------ */

/* The TextBox view's context is the TextBox itself (its own input callback
 * relies on that), not the app, so the view to return to is kept here. */
static uint32_t info_return_view = PmfViewMainMenu;

static void pmf_show_info(PmfAuditApp* app, const char* text, PmfView return_view) {
    info_return_view = return_view;
    text_box_reset(app->text_box);
    text_box_set_text(app->text_box, text);
    text_box_set_focus(app->text_box, TextBoxFocusStart);
    view_dispatcher_switch_to_view(app->view_dispatcher, PmfViewInfo);
}

static void pmf_build_detail_text(PmfAuditApp* app, uint8_t ap_index) {
    const PmfAp* ap = &app->aps[ap_index];
    size_t pos = 0;
    char* dst = app->info_text;
    size_t size = sizeof(app->info_text);
    dst[0] = '\0';

    pmf_append_wrapped(dst, size, &pos, pmf_ap_display_name(ap), 20);
    if(ap->hidden) pmf_text_append(dst, size, &pos, "(hidden SSID)\n");
    pmf_text_append(dst, size, &pos, "BSSID:\n");
    pmf_text_append(dst, size, &pos, ap->bssid);
    pmf_text_append(dst, size, &pos, "\n");
    char buf[48];
    snprintf(buf, sizeof(buf), "Channel: %u\n", ap->channel);
    pmf_text_append(dst, size, &pos, buf);
    snprintf(buf, sizeof(buf), "Signal: %d dBm\n", ap->rssi);
    pmf_text_append(dst, size, &pos, buf);
    snprintf(buf, sizeof(buf), "Enc: %s\n", pmf_enc_to_str(ap->enc));
    pmf_text_append(dst, size, &pos, buf);
    snprintf(buf, sizeof(buf), "PMF capable: %s\n", ap->mfpc ? "yes" : "no");
    pmf_text_append(dst, size, &pos, buf);
    snprintf(buf, sizeof(buf), "PMF required: %s\n", ap->mfpr ? "yes" : "no");
    pmf_text_append(dst, size, &pos, buf);
    snprintf(buf, sizeof(buf), "Deauth-immune: %s\n", ap->mfpr ? "YES" : "NO");
    pmf_text_append(dst, size, &pos, buf);
    snprintf(buf, sizeof(buf), "BIP: %s\n", ap->bip ? "yes" : "no");
    pmf_text_append(dst, size, &pos, buf);
    snprintf(buf, sizeof(buf), "WPS: %s\n", ap->wps ? "on" : (ap->wps_adv ? "advertised" : "off"));
    pmf_text_append(dst, size, &pos, buf);
    snprintf(buf, sizeof(buf), "Clients seen: %u\n", ap->clients);
    pmf_text_append(dst, size, &pos, buf);

    pmf_text_append(dst, size, &pos, "\nFindings:\n");
    if(ap->finding_count == 0) {
        pmf_text_append(dst, size, &pos, "None - looks clean.\n");
        if(ap->mfpr) {
            pmf_text_append(dst, size, &pos, "PMF Required: clients\ncan't be deauthed off.\n");
        }
    } else {
        for(uint8_t i = 0; i < ap->finding_count; i++) {
            pmf_text_append(dst, size, &pos, "- ");
            pmf_append_wrapped(dst, size, &pos, ap->findings[i].label, 18);
            pmf_text_append(dst, size, &pos, "  ");
            pmf_append_wrapped(dst, size, &pos, ap->findings[i].fix, 20);
        }
    }
}

static const char* pmf_about_text = "Boot Sniffer\n"
                                    "\n"
                                    "Shows which nearby\n"
                                    "2.4 GHz networks are\n"
                                    "immune to deauth\n"
                                    "attacks (PMF\n"
                                    "Required), and other\n"
                                    "weak settings.\n"
                                    "\n"
                                    "Uses the built-in\n"
                                    "Wi-Fi radio, no\n"
                                    "devboard needed.\n"
                                    "Detection only: it\n"
                                    "never attacks or\n"
                                    "joins a network.\n"
                                    "Audit your own\n"
                                    "networks only.\n"
                                    "\n"
                                    "2.4 GHz only - 5 GHz\n"
                                    "networks are not\n"
                                    "seen.\n"
                                    "\n"
                                    "Based on Boot Sniffer\n"
                                    "2.4 by Anthony Lee\n"
                                    "(MIT license).\n";

/* ------------------------------------------------------------------ */
/* Results view callbacks                                              */
/* ------------------------------------------------------------------ */

static void pmf_results_reset(PmfAuditApp* app, PmfResultsModel* model, uint8_t mode) {
    model->mode = mode;
    pmf_results_rebuild(app, mode);
    model->selected = 0;
    for(uint8_t i = 0; i < app->row_count; i++) {
        if(pmf_row_selectable(&app->rows[i])) {
            model->selected = i;
            break;
        }
    }
    model->scroll = 0;
}

static void pmf_results_enter(void* context) {
    PmfAuditApp* app = context;
    with_view_model(
        app->results_view,
        PmfResultsModel * model,
        { pmf_results_reset(app, model, PmfResultsModeFindings); },
        true);
}

static bool pmf_results_input(InputEvent* event, void* context) {
    PmfAuditApp* app = context;
    if(event->type == InputTypeShort || event->type == InputTypeRepeat) {
        if(event->key == InputKeyUp) {
            pmf_results_move_selection(app, -1);
            return true;
        }
        if(event->key == InputKeyDown) {
            pmf_results_move_selection(app, 1);
            return true;
        }
    }
    if(event->type == InputTypeShort && event->key == InputKeyOk) {
        PmfResultsModel* model = view_get_model(app->results_view);
        int16_t selected = model->selected;
        view_commit_model(app->results_view, false);
        if(selected < 0 || selected >= app->row_count) return true;
        PmfRow* row = &app->rows[selected];
        if(row->kind == PmfRowAllAps) {
            with_view_model(
                app->results_view,
                PmfResultsModel * m,
                { pmf_results_reset(app, m, PmfResultsModeAll); },
                true);
            return true;
        }
        if(row->kind == PmfRowAp) {
            pmf_build_detail_text(app, row->ap_index);
            pmf_show_info(app, app->info_text, PmfViewResults);
        }
        return true;
    }
    if(event->type == InputTypeShort && event->key == InputKeyBack) {
        PmfResultsModel* model = view_get_model(app->results_view);
        uint8_t mode = model->mode;
        view_commit_model(app->results_view, false);
        if(mode == PmfResultsModeAll) {
            /* Back from All APs returns to the grouped findings. */
            with_view_model(
                app->results_view,
                PmfResultsModel * m,
                { pmf_results_reset(app, m, PmfResultsModeFindings); },
                true);
            return true;
        }
        return false; /* previous callback: main menu */
    }
    return false;
}

static uint32_t pmf_results_previous(void* context) {
    (void)context;
    return PmfViewMainMenu;
}

static uint32_t pmf_info_previous(void* context) {
    (void)context;
    return info_return_view;
}

/* ------------------------------------------------------------------ */
/* Main menu + dispatcher callbacks                                    */
/* ------------------------------------------------------------------ */

static void pmf_submenu_callback(void* context, uint32_t index) {
    PmfAuditApp* app = context;
    if(index == 0) {
        app->scan_abort = false;
        app->ap_count = 0;
        view_dispatcher_switch_to_view(app->view_dispatcher, PmfViewScan);
        app->worker_cmd = PmfWorkerStartScan;
    } else if(index == 1) {
        pmf_show_info(app, pmf_about_text, PmfViewMainMenu);
    }
}

static bool pmf_custom_event_callback(void* context, uint32_t event) {
    PmfAuditApp* app = context;
    if(event == PmfEventScanDone) {
        if(app->ap_count == 0) {
            snprintf(
                app->info_text,
                sizeof(app->info_text),
                "No networks found.\n"
                "\n"
                "Try again closer to\n"
                "an access point.\n"
                "\n"
                "5 GHz networks are\n"
                "not seen - this is\n"
                "2.4 GHz only.\n");
            pmf_show_info(app, app->info_text, PmfViewMainMenu);
        } else {
            view_dispatcher_switch_to_view(app->view_dispatcher, PmfViewResults);
        }
        return true;
    }
    if(event == PmfEventScanError) {
        snprintf(
            app->info_text,
            sizeof(app->info_text),
            "Could not scan.\n"
            "\n"
            "%s\n"
            "\n"
            "Close other Wi-Fi\n"
            "apps and try again.\n",
            app->error_text);
        pmf_show_info(app, app->info_text, PmfViewMainMenu);
        return true;
    }
    return false;
}

static bool pmf_navigation_callback(void* context) {
    /* Reached only from the main menu: exit the app. */
    (void)context;
    return true;
}

/* ------------------------------------------------------------------ */
/* App alloc / free / entry point                                      */
/* ------------------------------------------------------------------ */

static PmfAuditApp* pmf_audit_app_alloc(void) {
    PmfAuditApp* app = malloc(sizeof(PmfAuditApp));
    memset(app, 0, sizeof(PmfAuditApp));
    app->worker_cmd = PmfWorkerIdle;
    info_return_view = PmfViewMainMenu;

    app->gui = furi_record_open(RECORD_GUI);
    app->view_dispatcher = view_dispatcher_alloc();
    view_dispatcher_set_event_callback_context(app->view_dispatcher, app);
    view_dispatcher_set_custom_event_callback(app->view_dispatcher, pmf_custom_event_callback);
    view_dispatcher_set_navigation_event_callback(app->view_dispatcher, pmf_navigation_callback);
    view_dispatcher_attach_to_gui(app->view_dispatcher, app->gui, ViewDispatcherTypeFullscreen);

    app->submenu = submenu_alloc();
    submenu_add_item(app->submenu, "Scan", 0, pmf_submenu_callback, app);
    submenu_add_item(app->submenu, "About", 1, pmf_submenu_callback, app);
    submenu_set_header(app->submenu, "Boot Sniffer");
    view_dispatcher_add_view(app->view_dispatcher, PmfViewMainMenu, submenu_get_view(app->submenu));

    app->scan_view = view_alloc();
    view_allocate_model(app->scan_view, ViewModelTypeLocking, sizeof(PmfScanModel));
    view_set_context(app->scan_view, app);
    view_set_draw_callback(app->scan_view, pmf_scan_draw);
    view_set_input_callback(app->scan_view, pmf_scan_input);
    view_set_previous_callback(app->scan_view, pmf_scan_previous);
    view_dispatcher_add_view(app->view_dispatcher, PmfViewScan, app->scan_view);

    app->results_view = view_alloc();
    view_allocate_model(app->results_view, ViewModelTypeLocking, sizeof(PmfResultsModel));
    with_view_model(app->results_view, PmfResultsModel * model, { model->app = app; }, false);
    view_set_context(app->results_view, app);
    view_set_draw_callback(app->results_view, pmf_results_draw);
    view_set_input_callback(app->results_view, pmf_results_input);
    view_set_previous_callback(app->results_view, pmf_results_previous);
    view_set_enter_callback(app->results_view, pmf_results_enter);
    view_dispatcher_add_view(app->view_dispatcher, PmfViewResults, app->results_view);

    app->text_box = text_box_alloc();
    text_box_set_font(app->text_box, TextBoxFontText);
    view_set_previous_callback(text_box_get_view(app->text_box), pmf_info_previous);
    view_dispatcher_add_view(app->view_dispatcher, PmfViewInfo, text_box_get_view(app->text_box));

    app->radio = pmf_radio_alloc();
    if(app->radio == NULL) FURI_LOG_W(TAG, "radio alloc failed");

    app->worker_thread = furi_thread_alloc();
    furi_thread_set_name(app->worker_thread, "BootSnifferWorker");
    furi_thread_set_stack_size(app->worker_thread, 4096);
    furi_thread_set_callback(app->worker_thread, pmf_worker_thread);
    furi_thread_set_context(app->worker_thread, app);
    furi_thread_start(app->worker_thread);

    return app;
}

static void pmf_audit_app_free(PmfAuditApp* app) {
    app->scan_abort = true;
    app->worker_cmd = PmfWorkerExit;
    furi_thread_join(app->worker_thread);
    furi_thread_free(app->worker_thread);

    pmf_radio_free(app->radio); /* gives the radio back if still held */

    view_dispatcher_remove_view(app->view_dispatcher, PmfViewMainMenu);
    view_dispatcher_remove_view(app->view_dispatcher, PmfViewScan);
    view_dispatcher_remove_view(app->view_dispatcher, PmfViewResults);
    view_dispatcher_remove_view(app->view_dispatcher, PmfViewInfo);
    submenu_free(app->submenu);
    view_free(app->scan_view);
    view_free(app->results_view);
    text_box_free(app->text_box);
    view_dispatcher_free(app->view_dispatcher);
    furi_record_close(RECORD_GUI);
    free(app);
}

int32_t boot_sniffer_app(void* p) {
    (void)p;
    PmfAuditApp* app = pmf_audit_app_alloc();
    view_dispatcher_switch_to_view(app->view_dispatcher, PmfViewMainMenu);
    view_dispatcher_run(app->view_dispatcher);
    pmf_audit_app_free(app);
    return 0;
}
