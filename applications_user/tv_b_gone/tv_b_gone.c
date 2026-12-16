// TV-B-Gone — blasts every TV "Power" code from the universal IR database so
// nearby televisions switch off. Reuses the firmware's infrared brute-force
// library (the same one the stock Universal Remote uses) against the shipped
// tv.ir file, so no IR protocol encoding is reimplemented here.
// License: MIT (Flipper32 contributors).
#include <furi.h>
#include <furi_hal.h>
#include <gui/gui.h>
#include <gui/view_dispatcher.h>
#include <gui/modules/submenu.h>
#include <gui/view.h>
#include <gui/elements.h>
#include <storage/storage.h>

#include "../../lib/infrared/signal/infrared_brute_force.h"

#define TAG "TvBGone"

#define TV_DB_PATH   "/ext/infrared/assets/tv.ir"
#define POWER_RECORD 0
#define SEND_GAP_MS  180 // pause between codes so sets can register

typedef enum {
    ViewMenu,
    ViewBlast,
} ViewId;

typedef struct {
    uint32_t total;
    uint32_t sent;
    bool done;
    bool error;
    char errmsg[64];
} BlastModel;

typedef struct {
    Gui* gui;
    ViewDispatcher* view_dispatcher;
    Submenu* menu;
    View* blast_view;

    InfraredBruteForce* bf;
    FuriThread* worker;
    volatile bool abort;
} TvApp;

// ---------------------------------------------------------------------------
// Blast worker
// ---------------------------------------------------------------------------

static void blast_set_error(TvApp* app, const char* msg) {
    with_view_model(
        app->blast_view,
        BlastModel * model,
        {
            model->error = true;
            model->done = true;
            strncpy(model->errmsg, msg, sizeof(model->errmsg) - 1);
            model->errmsg[sizeof(model->errmsg) - 1] = '\0';
        },
        true);
}

static int32_t blast_worker(void* ctx) {
    TvApp* app = ctx;

    infrared_brute_force_reset(app->bf);
    infrared_brute_force_set_db_filename(app->bf, TV_DB_PATH);
    infrared_brute_force_add_record(app->bf, POWER_RECORD, "Power");

    InfraredErrorCode err = infrared_brute_force_calculate_messages(app->bf);
    if(INFRARED_ERROR_PRESENT(err)) {
        blast_set_error(app, "Can't read tv.ir database");
        return 0;
    }

    uint32_t count = 0;
    if(!infrared_brute_force_start(app->bf, POWER_RECORD, &count) || count == 0) {
        infrared_brute_force_stop(app->bf);
        blast_set_error(app, "No TV Power codes found");
        return 0;
    }

    with_view_model(
        app->blast_view, BlastModel * model, { model->total = count; }, true);

    for(uint32_t i = 0; i < count; i++) {
        if(app->abort) break;
        infrared_brute_force_send(app->bf, i);
        with_view_model(
            app->blast_view, BlastModel * model, { model->sent = i + 1; }, true);
        if(app->abort) break;
        furi_delay_ms(SEND_GAP_MS);
    }

    infrared_brute_force_stop(app->bf);
    with_view_model(app->blast_view, BlastModel * model, { model->done = true; }, true);
    return 0;
}

static void worker_stop(TvApp* app) {
    if(app->worker) {
        app->abort = true;
        furi_thread_join(app->worker);
        furi_thread_free(app->worker);
        app->worker = NULL;
    }
}

static void start_blast(TvApp* app) {
    worker_stop(app);
    app->abort = false;
    with_view_model(
        app->blast_view,
        BlastModel * model,
        {
            model->total = 0;
            model->sent = 0;
            model->done = false;
            model->error = false;
            model->errmsg[0] = '\0';
        },
        true);
    view_dispatcher_switch_to_view(app->view_dispatcher, ViewBlast);
    app->worker = furi_thread_alloc_ex("TvBGoneWorker", 4096, blast_worker, app);
    furi_thread_start(app->worker);
}

// ---------------------------------------------------------------------------
// Blast view: draw + input
// ---------------------------------------------------------------------------

static void blast_draw(Canvas* canvas, void* model_) {
    BlastModel* model = model_;
    canvas_clear(canvas);
    canvas_set_font(canvas, FontPrimary);
    canvas_draw_str_aligned(canvas, 64, 10, AlignCenter, AlignCenter, "TV-B-Gone");
    canvas_set_font(canvas, FontSecondary);

    if(model->error) {
        elements_multiline_text_aligned(
            canvas, 64, 34, AlignCenter, AlignCenter, model->errmsg);
        canvas_draw_str_aligned(canvas, 64, 58, AlignCenter, AlignCenter, "Back to exit");
        return;
    }

    char buf[32];
    snprintf(buf, sizeof(buf), "%lu / %lu", (unsigned long)model->sent, (unsigned long)model->total);
    canvas_draw_str_aligned(canvas, 64, 28, AlignCenter, AlignCenter, buf);

    const int x = 14, y = 38, w = 100, h = 8;
    canvas_draw_frame(canvas, x, y, w, h);
    if(model->total > 0) {
        int fill = (int)(((uint32_t)(w - 2) * model->sent) / model->total);
        if(fill > 0) canvas_draw_box(canvas, x + 1, y + 1, fill, h - 2);
    }

    const char* hint = model->done ? "Done - Back to exit" : "Sending... Back to stop";
    canvas_draw_str_aligned(canvas, 64, 58, AlignCenter, AlignCenter, hint);
}

static bool blast_input(InputEvent* event, void* ctx) {
    TvApp* app = ctx;
    if(event->type == InputTypeShort && event->key == InputKeyBack) {
        app->abort = true; // stop the sweep; nav callback returns to the menu
        return false; // let the dispatcher run the previous-view navigation
    }
    return false;
}

static uint32_t blast_prev(void* ctx) {
    TvApp* app = ctx;
    app->abort = true;
    return ViewMenu;
}

// ---------------------------------------------------------------------------
// Menu
// ---------------------------------------------------------------------------

static void menu_cb(void* ctx, uint32_t index) {
    TvApp* app = ctx;
    if(index == 0) {
        start_blast(app);
    } else if(index == 1) {
        with_view_model(
            app->blast_view,
            BlastModel * model,
            {
                model->error = true;
                model->done = true;
                strncpy(
                    model->errmsg,
                    "Blasts all TV power\ncodes from tv.ir.\nMIT - Flipper32",
                    sizeof(model->errmsg) - 1);
                model->errmsg[sizeof(model->errmsg) - 1] = '\0';
            },
            true);
        view_dispatcher_switch_to_view(app->view_dispatcher, ViewBlast);
    }
}

static uint32_t menu_exit(void* ctx) {
    UNUSED(ctx);
    return VIEW_NONE;
}

// ---------------------------------------------------------------------------
// Lifecycle
// ---------------------------------------------------------------------------

static TvApp* tv_app_alloc(void) {
    TvApp* app = malloc(sizeof(TvApp));
    memset(app, 0, sizeof(TvApp));

    app->bf = infrared_brute_force_alloc();

    app->gui = furi_record_open(RECORD_GUI);
    app->view_dispatcher = view_dispatcher_alloc();
    view_dispatcher_set_event_callback_context(app->view_dispatcher, app);
    view_dispatcher_attach_to_gui(app->view_dispatcher, app->gui, ViewDispatcherTypeFullscreen);

    app->menu = submenu_alloc();
    submenu_set_header(app->menu, "TV-B-Gone");
    submenu_add_item(app->menu, "Blast TV Power codes", 0, menu_cb, app);
    submenu_add_item(app->menu, "About", 1, menu_cb, app);
    view_set_previous_callback(submenu_get_view(app->menu), menu_exit);
    view_dispatcher_add_view(app->view_dispatcher, ViewMenu, submenu_get_view(app->menu));

    app->blast_view = view_alloc();
    view_allocate_model(app->blast_view, ViewModelTypeLocking, sizeof(BlastModel));
    view_set_context(app->blast_view, app);
    view_set_draw_callback(app->blast_view, blast_draw);
    view_set_input_callback(app->blast_view, blast_input);
    view_set_previous_callback(app->blast_view, blast_prev);
    view_dispatcher_add_view(app->view_dispatcher, ViewBlast, app->blast_view);

    return app;
}

static void tv_app_free(TvApp* app) {
    worker_stop(app);
    infrared_brute_force_free(app->bf);

    view_dispatcher_remove_view(app->view_dispatcher, ViewMenu);
    view_dispatcher_remove_view(app->view_dispatcher, ViewBlast);
    submenu_free(app->menu);
    view_free(app->blast_view);
    view_dispatcher_free(app->view_dispatcher);
    furi_record_close(RECORD_GUI);
    free(app);
}

int32_t tv_b_gone_app(void* p) {
    UNUSED(p);
    TvApp* app = tv_app_alloc();
    view_dispatcher_switch_to_view(app->view_dispatcher, ViewMenu);
    view_dispatcher_run(app->view_dispatcher);
    tv_app_free(app);
    return 0;
}
