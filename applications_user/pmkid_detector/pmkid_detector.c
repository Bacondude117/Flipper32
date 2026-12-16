/*
 * pmkid_detector.c - PMKID / deauth detector UI.
 *
 * Uses the T-Embed's own Wi-Fi in promiscuous mode to watch for:
 *   - WPA2 PMKIDs in EAPOL message 1 (the value a hashcat 22000 attack
 *     needs; capturing one does not crack anything by itself),
 *   - deauthentication / disassociation floods aimed at an AP.
 * Detection only: it never transmits. Modeled on the Boot Sniffer app.
 *
 * Copyright (c) 2026 Flipper32 contributors. MIT License (see LICENSE).
 */
#include "pmkid_radio.h"

#include <furi.h>
#include <gui/gui.h>
#include <gui/view_dispatcher.h>
#include <gui/view.h>
#include <gui/modules/submenu.h>
#include <gui/modules/text_box.h>
#include <stdio.h>
#include <string.h>

#define TAG "PmkidDetector"

typedef enum {
    ViewMenu,
    ViewMonitor,
    ViewResults,
    ViewInfo,
} PmkidView;

typedef enum {
    EventMonitorStopped,
    EventMonitorError,
} PmkidCustomEvent;

typedef enum {
    WorkerIdle,
    WorkerStart,
    WorkerExit,
} WorkerCmd;

typedef struct {
    uint8_t bssid[6];
    char ssid[PMKID_MAX_SSID_LEN + 1];
    uint8_t channel;
    int8_t rssi;
    bool has_pmkid;
    uint8_t pmkid[PMKID_LEN];
    uint32_t deauth_count;
    uint32_t disassoc_count;
} ApRow;

typedef struct {
    Gui* gui;
    ViewDispatcher* view_dispatcher;
    Submenu* submenu;
    TextBox* text_box;
    View* monitor_view;
    View* results_view;
    FuriThread* worker_thread;
    PmkidRadio* radio;

    ApRow aps[PMKID_MAX_APS];
    uint8_t ap_count;
    uint16_t pmkid_total;
    uint32_t deauth_total;

    char info_text[1024];
    char error_text[64];

    volatile uint8_t worker_cmd;
    volatile bool abort;
} App;

typedef struct {
    uint8_t channel;
    uint16_t aps_found;
    bool starting;
} MonitorModel;

typedef struct {
    App* app;
    int16_t selected;
    int16_t scroll;
} ResultsModel;

static uint32_t info_return_view = ViewMenu;

/* ------------------------------------------------------------------ */
/* Worker: hop channels until Back, then snapshot the engine          */
/* ------------------------------------------------------------------ */

static void monitor_error(App* app, const char* reason) {
    snprintf(app->error_text, sizeof(app->error_text), "%s", reason);
    view_dispatcher_send_custom_event(app->view_dispatcher, EventMonitorError);
}

static bool should_stop(App* app) {
    return app->abort || app->worker_cmd == WorkerExit;
}

static void snapshot(App* app) {
    const PmkidEngine* e = pmkid_radio_engine(app->radio);
    app->ap_count = 0;
    app->pmkid_total = 0;
    app->deauth_total = 0;
    for(int i = 0; i < PMKID_MAX_APS && app->ap_count < PMKID_MAX_APS; i++) {
        const PmkidAp* s = &e->aps[i];
        if(!s->used) continue;
        ApRow* d = &app->aps[app->ap_count++];
        memset(d, 0, sizeof(*d));
        memcpy(d->bssid, s->bssid, 6);
        uint8_t n = s->ssid_len > PMKID_MAX_SSID_LEN ? PMKID_MAX_SSID_LEN : s->ssid_len;
        memcpy(d->ssid, s->ssid, n);
        d->ssid[n] = 0;
        d->channel = s->channel;
        d->rssi = s->rssi;
        d->has_pmkid = s->has_pmkid;
        memcpy(d->pmkid, s->pmkid, PMKID_LEN);
        d->deauth_count = s->deauth_count;
        d->disassoc_count = s->disassoc_count;
        if(s->has_pmkid) app->pmkid_total++;
        app->deauth_total += s->deauth_count + s->disassoc_count;
    }
    /* Sort: PMKIDs first, then most deauths, then strongest signal. */
    for(uint8_t i = 1; i < app->ap_count; i++) {
        ApRow tmp = app->aps[i];
        uint8_t j = i;
        while(j > 0) {
            ApRow* p = &app->aps[j - 1];
            bool greater = (tmp.has_pmkid && !p->has_pmkid) ||
                           (tmp.has_pmkid == p->has_pmkid &&
                            (tmp.deauth_count + tmp.disassoc_count >
                             p->deauth_count + p->disassoc_count)) ||
                           (tmp.has_pmkid == p->has_pmkid &&
                            (tmp.deauth_count + tmp.disassoc_count ==
                             p->deauth_count + p->disassoc_count) &&
                            tmp.rssi > p->rssi);
            if(!greater) break;
            app->aps[j] = *p;
            j--;
        }
        app->aps[j] = tmp;
    }
}

static int32_t worker_thread(void* context) {
    App* app = context;
    while(true) {
        if(app->worker_cmd == WorkerExit) break;
        if(app->worker_cmd != WorkerStart) {
            furi_delay_ms(50);
            continue;
        }
        app->worker_cmd = WorkerIdle;
        app->abort = false;

        with_view_model(
            app->monitor_view,
            MonitorModel * model,
            {
                model->starting = true;
                model->aps_found = 0;
                model->channel = 0;
            },
            true);

        if(app->radio == NULL) {
            monitor_error(app, "Not enough memory");
            continue;
        }
        if(!pmkid_radio_start(app->radio)) {
            monitor_error(app, pmkid_radio_error(app->radio));
            continue;
        }

        uint8_t first, count;
        pmkid_radio_channels(app->radio, &first, &count);
        bool hopped = false;

        with_view_model(
            app->monitor_view, MonitorModel * model, { model->starting = false; }, true);

        /* Hop continuously, ~400 ms a channel, until the user backs out. */
        while(!should_stop(app)) {
            for(uint8_t i = 0; i < count && !should_stop(app); i++) {
                uint8_t ch = (uint8_t)(first + i);
                if(!pmkid_radio_set_channel(app->radio, ch)) continue;
                hopped = true;
                for(uint32_t waited = 0; waited < 400 && !should_stop(app); waited += 100) {
                    furi_delay_ms(100);
                    uint32_t found = pmkid_radio_found(app->radio);
                    with_view_model(
                        app->monitor_view,
                        MonitorModel * model,
                        {
                            model->aps_found = (uint16_t)(found > 9999 ? 9999 : found);
                            model->channel = ch;
                        },
                        true);
                }
            }
        }

        pmkid_radio_stop(app->radio);
        if(app->worker_cmd == WorkerExit) break;

        if(!hopped) {
            monitor_error(app, "Radio refused every channel");
            continue;
        }
        snapshot(app);
        view_dispatcher_send_custom_event(app->view_dispatcher, EventMonitorStopped);
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Monitor view                                                        */
/* ------------------------------------------------------------------ */

static void monitor_draw(Canvas* canvas, void* context) {
    MonitorModel* model = context;
    canvas_clear(canvas);
    canvas_set_font(canvas, FontPrimary);
    canvas_draw_str(canvas, 2, 12, "PMKID / Deauth");
    canvas_set_font(canvas, FontSecondary);
    if(model->starting) {
        canvas_draw_str(canvas, 2, 30, "Taking the radio...");
    } else {
        char line[32];
        snprintf(line, sizeof(line), "Channel %u", model->channel);
        canvas_draw_str(canvas, 2, 28, line);
        snprintf(line, sizeof(line), "APs seen: %u", model->aps_found);
        canvas_draw_str(canvas, 2, 40, line);
        canvas_draw_str(canvas, 2, 52, "Listening (no TX)");
    }
    canvas_draw_str(canvas, 2, 62, "Back: results");
}

static bool monitor_input(InputEvent* event, void* context) {
    App* app = context;
    if(event->type == InputTypeShort && event->key == InputKeyBack) {
        app->abort = true; /* worker stops the radio and emits results */
        return true;
    }
    return false;
}

/* ------------------------------------------------------------------ */
/* Results view                                                        */
/* ------------------------------------------------------------------ */

static void draw_truncated(Canvas* canvas, int x, int y, const char* s, int max_w) {
    char buf[40];
    size_t n = strlen(s);
    if(n >= sizeof(buf)) n = sizeof(buf) - 1;
    memcpy(buf, s, n);
    buf[n] = 0;
    while(n > 0 && canvas_string_width(canvas, buf) > max_w) {
        buf[--n] = 0;
    }
    canvas_draw_str(canvas, x, y, buf);
}

static void ap_label(const ApRow* ap, char* out, size_t out_size) {
    if(ap->ssid[0]) {
        snprintf(out, out_size, "%s", ap->ssid);
    } else {
        snprintf(
            out,
            out_size,
            "%02X%02X%02X%02X%02X%02X",
            ap->bssid[0],
            ap->bssid[1],
            ap->bssid[2],
            ap->bssid[3],
            ap->bssid[4],
            ap->bssid[5]);
    }
}

static void results_draw(Canvas* canvas, void* context) {
    ResultsModel* model = context;
    App* app = model->app;
    canvas_clear(canvas);
    canvas_set_font(canvas, FontSecondary);

    if(app->ap_count == 0) {
        canvas_set_font(canvas, FontPrimary);
        canvas_draw_str(canvas, 2, 20, "No APs seen");
        canvas_set_font(canvas, FontSecondary);
        canvas_draw_str(canvas, 2, 36, "Move closer and retry.");
        canvas_draw_str(canvas, 2, 62, "Back: menu");
        return;
    }

    /* Header line with totals. */
    char hdr[32];
    snprintf(hdr, sizeof(hdr), "PMKID:%u Deauth:%lu", app->pmkid_total, (unsigned long)app->deauth_total);
    canvas_draw_str(canvas, 2, 8, hdr);
    canvas_draw_line(canvas, 0, 10, 128, 10);

    /* Up to 4 rows from scroll. */
    const int row_h = 12;
    const int top = 20;
    int visible = 4;
    for(int r = 0; r < visible; r++) {
        int idx = model->scroll + r;
        if(idx >= app->ap_count) break;
        const ApRow* ap = &app->aps[idx];
        int y = top + r * row_h;
        if(idx == model->selected) {
            canvas_draw_box(canvas, 0, y - 9, 128, row_h);
            canvas_set_color(canvas, ColorWhite);
        }
        char label[40];
        ap_label(ap, label, sizeof(label));
        draw_truncated(canvas, 2, y, label, 80);
        char flags[16];
        if(ap->has_pmkid) {
            snprintf(flags, sizeof(flags), "PMKID");
        } else if(ap->deauth_count + ap->disassoc_count) {
            snprintf(flags, sizeof(flags), "DA%lu", (unsigned long)(ap->deauth_count + ap->disassoc_count));
        } else {
            snprintf(flags, sizeof(flags), "ch%u", ap->channel);
        }
        int fw = canvas_string_width(canvas, flags);
        canvas_draw_str(canvas, 126 - fw, y, flags);
        if(idx == model->selected) canvas_set_color(canvas, ColorBlack);
    }
}

static void build_detail(App* app, uint8_t idx) {
    const ApRow* ap = &app->aps[idx];
    char* p = app->info_text;
    size_t cap = sizeof(app->info_text);
    int w = 0;
    char label[40];
    ap_label(ap, label, sizeof(label));
    w += snprintf(p + w, cap - w, "%s\n", label);
    w += snprintf(
        p + w,
        cap - w,
        "BSSID %02X:%02X:%02X:%02X:%02X:%02X\n",
        ap->bssid[0],
        ap->bssid[1],
        ap->bssid[2],
        ap->bssid[3],
        ap->bssid[4],
        ap->bssid[5]);
    w += snprintf(p + w, cap - w, "Channel %u  RSSI %d\n", ap->channel, ap->rssi);
    w += snprintf(
        p + w,
        cap - w,
        "Deauth %lu  Disassoc %lu\n",
        (unsigned long)ap->deauth_count,
        (unsigned long)ap->disassoc_count);
    if(ap->has_pmkid) {
        w += snprintf(p + w, cap - w, "\nPMKID:\n");
        for(int i = 0; i < PMKID_LEN; i++) {
            w += snprintf(p + w, cap - w, "%02x", ap->pmkid[i]);
        }
        w += snprintf(p + w, cap - w, "\n\nUse with hashcat -m 22000.");
    } else {
        w += snprintf(p + w, cap - w, "\nNo PMKID captured.");
    }
}

static void results_move(ResultsModel* model, int8_t dir) {
    App* app = model->app;
    if(app->ap_count == 0) return;
    int16_t sel = model->selected + dir;
    if(sel < 0) sel = 0;
    if(sel >= app->ap_count) sel = app->ap_count - 1;
    model->selected = sel;
    if(sel < model->scroll) model->scroll = sel;
    if(sel >= model->scroll + 4) model->scroll = sel - 3;
}

static bool results_input(InputEvent* event, void* context) {
    App* app = context;
    bool handled = false;
    if(event->type == InputTypeShort || event->type == InputTypeRepeat) {
        if(event->key == InputKeyUp) {
            with_view_model(
                app->results_view, ResultsModel * model, { results_move(model, -1); }, true);
            handled = true;
        } else if(event->key == InputKeyDown) {
            with_view_model(
                app->results_view, ResultsModel * model, { results_move(model, +1); }, true);
            handled = true;
        }
    }
    if(event->type == InputTypeShort && event->key == InputKeyOk) {
        uint8_t sel = 0;
        bool have = false;
        with_view_model(
            app->results_view,
            ResultsModel * model,
            {
                if(app->ap_count) {
                    sel = (uint8_t)model->selected;
                    have = true;
                }
            },
            false);
        if(have) {
            build_detail(app, sel);
            text_box_reset(app->text_box);
            text_box_set_text(app->text_box, app->info_text);
            info_return_view = ViewResults;
            view_dispatcher_switch_to_view(app->view_dispatcher, ViewInfo);
        }
        handled = true;
    }
    if(event->type == InputTypeShort && event->key == InputKeyBack) {
        view_dispatcher_switch_to_view(app->view_dispatcher, ViewMenu);
        handled = true;
    }
    return handled;
}

static void results_enter(void* context) {
    App* app = context;
    with_view_model(
        app->results_view,
        ResultsModel * model,
        {
            model->selected = 0;
            model->scroll = 0;
        },
        true);
}

/* ------------------------------------------------------------------ */
/* Navigation / menu                                                   */
/* ------------------------------------------------------------------ */

static const char* about_text =
    "PMKID / Deauth detector\n\n"
    "Listens on 2.4 GHz with the\n"
    "T-Embed's own Wi-Fi. It never\n"
    "transmits.\n\n"
    "PMKID: captured from EAPOL\n"
    "message 1; feed to hashcat\n"
    "-m 22000 against your own net.\n\n"
    "Deauth/Disassoc: counts frames\n"
    "that kick clients off an AP.\n\n"
    "Only test networks you own or\n"
    "are allowed to assess.";

static void submenu_callback(void* context, uint32_t index) {
    App* app = context;
    if(index == 0) {
        view_dispatcher_switch_to_view(app->view_dispatcher, ViewMonitor);
        app->worker_cmd = WorkerStart;
    } else {
        text_box_reset(app->text_box);
        text_box_set_text(app->text_box, about_text);
        info_return_view = ViewMenu;
        view_dispatcher_switch_to_view(app->view_dispatcher, ViewInfo);
    }
}

static bool custom_event_callback(void* context, uint32_t event) {
    App* app = context;
    if(event == EventMonitorStopped) {
        view_dispatcher_switch_to_view(app->view_dispatcher, ViewResults);
        return true;
    }
    if(event == EventMonitorError) {
        text_box_reset(app->text_box);
        snprintf(
            app->info_text, sizeof(app->info_text), "Monitor failed:\n\n%s", app->error_text);
        text_box_set_text(app->text_box, app->info_text);
        info_return_view = ViewMenu;
        view_dispatcher_switch_to_view(app->view_dispatcher, ViewInfo);
        return true;
    }
    return false;
}

static uint32_t monitor_previous(void* context) {
    App* app = context;
    app->abort = true;
    return ViewResults; /* Back from monitor shows what was captured */
}

static uint32_t results_previous(void* context) {
    (void)context;
    return ViewMenu;
}

static uint32_t info_previous(void* context) {
    (void)context;
    return info_return_view;
}

static bool navigation_callback(void* context) {
    App* app = context;
    view_dispatcher_stop(app->view_dispatcher);
    return true;
}

/* ------------------------------------------------------------------ */
/* Lifecycle                                                           */
/* ------------------------------------------------------------------ */

static App* app_alloc(void) {
    App* app = malloc(sizeof(App));
    memset(app, 0, sizeof(App));
    app->worker_cmd = WorkerIdle;
    info_return_view = ViewMenu;

    app->gui = furi_record_open(RECORD_GUI);
    app->view_dispatcher = view_dispatcher_alloc();
    view_dispatcher_set_event_callback_context(app->view_dispatcher, app);
    view_dispatcher_set_custom_event_callback(app->view_dispatcher, custom_event_callback);
    view_dispatcher_set_navigation_event_callback(app->view_dispatcher, navigation_callback);
    view_dispatcher_attach_to_gui(app->view_dispatcher, app->gui, ViewDispatcherTypeFullscreen);

    app->submenu = submenu_alloc();
    submenu_add_item(app->submenu, "Monitor", 0, submenu_callback, app);
    submenu_add_item(app->submenu, "About", 1, submenu_callback, app);
    submenu_set_header(app->submenu, "PMKID / Deauth");
    view_dispatcher_add_view(app->view_dispatcher, ViewMenu, submenu_get_view(app->submenu));

    app->monitor_view = view_alloc();
    view_allocate_model(app->monitor_view, ViewModelTypeLocking, sizeof(MonitorModel));
    view_set_context(app->monitor_view, app);
    view_set_draw_callback(app->monitor_view, monitor_draw);
    view_set_input_callback(app->monitor_view, monitor_input);
    view_set_previous_callback(app->monitor_view, monitor_previous);
    view_dispatcher_add_view(app->view_dispatcher, ViewMonitor, app->monitor_view);

    app->results_view = view_alloc();
    view_allocate_model(app->results_view, ViewModelTypeLocking, sizeof(ResultsModel));
    with_view_model(app->results_view, ResultsModel * model, { model->app = app; }, false);
    view_set_context(app->results_view, app);
    view_set_draw_callback(app->results_view, results_draw);
    view_set_input_callback(app->results_view, results_input);
    view_set_previous_callback(app->results_view, results_previous);
    view_set_enter_callback(app->results_view, results_enter);
    view_dispatcher_add_view(app->view_dispatcher, ViewResults, app->results_view);

    app->text_box = text_box_alloc();
    text_box_set_font(app->text_box, TextBoxFontText);
    view_set_previous_callback(text_box_get_view(app->text_box), info_previous);
    view_dispatcher_add_view(app->view_dispatcher, ViewInfo, text_box_get_view(app->text_box));

    app->radio = pmkid_radio_alloc();
    if(app->radio == NULL) FURI_LOG_W(TAG, "radio alloc failed");

    app->worker_thread = furi_thread_alloc();
    furi_thread_set_name(app->worker_thread, "PmkidWorker");
    furi_thread_set_stack_size(app->worker_thread, 4096);
    furi_thread_set_callback(app->worker_thread, worker_thread);
    furi_thread_set_context(app->worker_thread, app);
    furi_thread_start(app->worker_thread);
    return app;
}

static void app_free(App* app) {
    app->abort = true;
    app->worker_cmd = WorkerExit;
    furi_thread_join(app->worker_thread);
    furi_thread_free(app->worker_thread);

    pmkid_radio_free(app->radio);

    view_dispatcher_remove_view(app->view_dispatcher, ViewMenu);
    view_dispatcher_remove_view(app->view_dispatcher, ViewMonitor);
    view_dispatcher_remove_view(app->view_dispatcher, ViewResults);
    view_dispatcher_remove_view(app->view_dispatcher, ViewInfo);
    submenu_free(app->submenu);
    view_free(app->monitor_view);
    view_free(app->results_view);
    text_box_free(app->text_box);
    view_dispatcher_free(app->view_dispatcher);
    furi_record_close(RECORD_GUI);
    free(app);
}

int32_t pmkid_detector_app(void* p) {
    (void)p;
    App* app = app_alloc();
    view_dispatcher_switch_to_view(app->view_dispatcher, ViewMenu);
    view_dispatcher_run(app->view_dispatcher);
    app_free(app);
    return 0;
}
