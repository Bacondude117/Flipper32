// HTTP Client — a native, on-device HTTP tool for the Flipper32 firmware.
// Pick / connect a Wi-Fi network, compose a request (method + URL + headers +
// body), send it over the device's own Wi-Fi (no companion board), and view
// the response. License: MIT (Flipper32 contributors).
#include <furi.h>
#include <furi_hal.h>
#include <gui/gui.h>
#include <gui/view_dispatcher.h>
#include <gui/modules/submenu.h>
#include <gui/modules/variable_item_list.h>
#include <gui/modules/text_input.h>
#include <gui/modules/text_box.h>
#include <gui/modules/loading.h>
#include <storage/storage.h>

#include "native_http.h"
#include "http_util.h"

#define TAG "HttpClient"

#define MAX_NETS      16
#define MAX_SCAN      24
#define URL_CAP       512
#define HEADERS_CAP   512
#define BODY_CAP      1024
#define NETFILE_CAP   (MAX_NETS * (HTTP_SSID_CAP + HTTP_PW_CAP + 8))

#define NET_DIR  "/ext/apps_data/http_client"
#define NET_FILE NET_DIR "/networks.dat"

typedef enum {
    ViewMenu,
    ViewNetworks,
    ViewConfig,
    ViewTextInput,
    ViewLoading,
    ViewResponse,
} ViewId;

typedef enum {
    FieldUrl,
    FieldHeaders,
    FieldBody,
    FieldPassword,
} EditField;

typedef enum {
    OpNone,
    OpSend,
    OpScan,
} PendingOp;

typedef enum {
    EvtPoll = 100, // poll the HTTP worker
    EvtScanDone, // the scan worker finished
} HttpUiEvent;

// Submenu index scheme for the networks view.
#define NET_IDX_SCAN       0
#define NET_IDX_DISCONNECT 1
#define NET_IDX_SAVED_BASE 100
#define NET_IDX_FOUND_BASE 200

typedef struct {
    Gui* gui;
    ViewDispatcher* view_dispatcher;
    Storage* storage;

    Submenu* menu;
    Submenu* networks;
    VariableItemList* config;
    TextInput* text_input;
    TextBox* text_box;
    Loading* loading;

    NativeHttp* http;
    FuriTimer* poll_timer;
    FuriThread* scan_thread;

    VariableItem* item_wifi;
    VariableItem* item_method;
    VariableItem* item_url;
    VariableItem* item_headers;
    VariableItem* item_body;

    HttpMethod method;
    char url[URL_CAP];
    char headers[HEADERS_CAP];
    char body[BODY_CAP];
    char input_buf[BODY_CAP]; // scratch for text input (largest field)

    EditField edit_field;
    PendingOp pending_op;

    HttpNetEntry nets[MAX_NETS];
    int net_count;
    char scan_ssids[MAX_SCAN][HTTP_SSID_CAP];
    int scan_count;
    volatile bool scan_cancel;
    char pending_ssid[HTTP_SSID_CAP]; // SSID awaiting a password entry

    FuriString* display; // backing store for text_box text
} HttpApp;

static const char* const method_names[] = {"GET", "POST", "PUT", "DELETE"};

// ---------------------------------------------------------------------------
// Saved-network persistence
// ---------------------------------------------------------------------------

static void nets_load(HttpApp* app) {
    app->net_count = 0;
    File* f = storage_file_alloc(app->storage);
    if(storage_file_open(f, NET_FILE, FSAM_READ, FSOM_OPEN_EXISTING)) {
        char* buf = malloc(NETFILE_CAP);
        size_t rd = storage_file_read(f, buf, NETFILE_CAP);
        int n = http_netlist_parse(buf, rd, app->nets, MAX_NETS);
        if(n >= 0) app->net_count = n;
        free(buf);
    }
    storage_file_free(f);
}

static void nets_save(HttpApp* app) {
    storage_common_mkdir(app->storage, NET_DIR);
    char* buf = malloc(NETFILE_CAP);
    size_t w = http_netlist_serialize(app->nets, app->net_count, buf, NETFILE_CAP);
    File* f = storage_file_alloc(app->storage);
    if(storage_file_open(f, NET_FILE, FSAM_WRITE, FSOM_CREATE_ALWAYS)) {
        if(w > 0) storage_file_write(f, buf, w);
    }
    storage_file_free(f);
    free(buf);
}

// Insert or update a saved network (most-recent first). Returns nothing.
static void nets_remember(HttpApp* app, const char* ssid, const char* pw) {
    // Update if present.
    for(int i = 0; i < app->net_count; i++) {
        if(strcmp(app->nets[i].ssid, ssid) == 0) {
            strncpy(app->nets[i].pw, pw, HTTP_PW_CAP - 1);
            app->nets[i].pw[HTTP_PW_CAP - 1] = '\0';
            nets_save(app);
            return;
        }
    }
    // Insert at front (shift down; drop the oldest if full).
    int keep = app->net_count < MAX_NETS ? app->net_count : MAX_NETS - 1;
    for(int i = keep; i > 0; i--) {
        app->nets[i] = app->nets[i - 1];
    }
    strncpy(app->nets[0].ssid, ssid, HTTP_SSID_CAP - 1);
    app->nets[0].ssid[HTTP_SSID_CAP - 1] = '\0';
    strncpy(app->nets[0].pw, pw, HTTP_PW_CAP - 1);
    app->nets[0].pw[HTTP_PW_CAP - 1] = '\0';
    app->net_count = keep + 1;
    nets_save(app);
}

// ---------------------------------------------------------------------------
// Config view helpers
// ---------------------------------------------------------------------------

static void set_item_preview(VariableItem* item, const char* text) {
    // Show a short preview (VariableItemList right-column is narrow).
    char preview[20];
    if(text && text[0]) {
        strncpy(preview, text, sizeof(preview) - 1);
        preview[sizeof(preview) - 1] = '\0';
    } else {
        strcpy(preview, "(empty)");
    }
    variable_item_set_current_value_text(item, preview);
}

static void config_refresh(HttpApp* app) {
    char ssid[HTTP_SSID_CAP];
    if(native_http_wifi_current_ssid(app->http, ssid, sizeof(ssid))) {
        set_item_preview(app->item_wifi, ssid);
    } else {
        set_item_preview(app->item_wifi, "Setup");
    }
    variable_item_set_current_value_text(app->item_method, method_names[app->method]);
    set_item_preview(app->item_url, app->url);
    set_item_preview(app->item_headers, app->headers);
    set_item_preview(app->item_body, app->body);
}

// ---------------------------------------------------------------------------
// Networks view
// ---------------------------------------------------------------------------

static void networks_enter_cb(void* context, uint32_t index);

static bool ssid_is_saved(HttpApp* app, const char* ssid) {
    for(int i = 0; i < app->net_count; i++) {
        if(strcmp(app->nets[i].ssid, ssid) == 0) return true;
    }
    return false;
}

static void networks_rebuild(HttpApp* app) {
    submenu_reset(app->networks);
    char ssid[HTTP_SSID_CAP];
    if(native_http_wifi_is_connected(app->http) &&
       native_http_wifi_current_ssid(app->http, ssid, sizeof(ssid))) {
        char hdr[48];
        snprintf(hdr, sizeof(hdr), "Wi-Fi: %s", ssid);
        submenu_set_header(app->networks, hdr);
    } else {
        submenu_set_header(app->networks, "Wi-Fi: not connected");
    }

    submenu_add_item(app->networks, "Scan for networks", NET_IDX_SCAN, networks_enter_cb, app);
    if(native_http_wifi_is_connected(app->http)) {
        submenu_add_item(app->networks, "Disconnect", NET_IDX_DISCONNECT, networks_enter_cb, app);
    }
    for(int i = 0; i < app->net_count; i++) {
        char label[40];
        snprintf(label, sizeof(label), "* %s", app->nets[i].ssid);
        submenu_add_item(
            app->networks, label, NET_IDX_SAVED_BASE + i, networks_enter_cb, app);
    }
    for(int j = 0; j < app->scan_count; j++) {
        if(ssid_is_saved(app, app->scan_ssids[j])) continue;
        submenu_add_item(
            app->networks, app->scan_ssids[j], NET_IDX_FOUND_BASE + j, networks_enter_cb, app);
    }
}

static int32_t scan_worker(void* ctx) {
    HttpApp* app = ctx;
    app->scan_count =
        native_http_wifi_scan(app->http, app->scan_ssids, MAX_SCAN, &app->scan_cancel);
    view_dispatcher_send_custom_event(app->view_dispatcher, EvtScanDone);
    return 0;
}

static void start_text_input(
    HttpApp* app,
    EditField field,
    const char* header,
    const char* current,
    size_t buf_size);

static void networks_enter_cb(void* context, uint32_t index) {
    HttpApp* app = context;
    if(index == NET_IDX_SCAN) {
        // Join a previous scan thread if any.
        if(app->scan_thread) {
            furi_thread_join(app->scan_thread);
            furi_thread_free(app->scan_thread);
            app->scan_thread = NULL;
        }
        app->scan_cancel = false;
        app->pending_op = OpScan;
        view_dispatcher_switch_to_view(app->view_dispatcher, ViewLoading);
        app->scan_thread = furi_thread_alloc_ex("HttpScan", 4096, scan_worker, app);
        furi_thread_start(app->scan_thread);
        return;
    }
    if(index == NET_IDX_DISCONNECT) {
        native_http_wifi_disconnect(app->http);
        networks_rebuild(app);
        return;
    }
    if(index >= NET_IDX_FOUND_BASE) {
        int j = (int)index - NET_IDX_FOUND_BASE;
        if(j >= 0 && j < app->scan_count) {
            strncpy(app->pending_ssid, app->scan_ssids[j], HTTP_SSID_CAP - 1);
            app->pending_ssid[HTTP_SSID_CAP - 1] = '\0';
            start_text_input(app, FieldPassword, "Password (empty = open)", "", HTTP_PW_CAP);
        }
        return;
    }
    if(index >= NET_IDX_SAVED_BASE) {
        int i = (int)index - NET_IDX_SAVED_BASE;
        if(i >= 0 && i < app->net_count) {
            native_http_wifi_connect(app->http, app->nets[i].ssid, app->nets[i].pw);
            networks_rebuild(app);
        }
        return;
    }
}

// ---------------------------------------------------------------------------
// Text input
// ---------------------------------------------------------------------------

static void text_input_done_cb(void* context) {
    HttpApp* app = context;
    switch(app->edit_field) {
    case FieldUrl:
        strncpy(app->url, app->input_buf, URL_CAP - 1);
        app->url[URL_CAP - 1] = '\0';
        config_refresh(app);
        view_dispatcher_switch_to_view(app->view_dispatcher, ViewConfig);
        break;
    case FieldHeaders:
        strncpy(app->headers, app->input_buf, HEADERS_CAP - 1);
        app->headers[HEADERS_CAP - 1] = '\0';
        config_refresh(app);
        view_dispatcher_switch_to_view(app->view_dispatcher, ViewConfig);
        break;
    case FieldBody:
        strncpy(app->body, app->input_buf, BODY_CAP - 1);
        app->body[BODY_CAP - 1] = '\0';
        config_refresh(app);
        view_dispatcher_switch_to_view(app->view_dispatcher, ViewConfig);
        break;
    case FieldPassword:
        nets_remember(app, app->pending_ssid, app->input_buf);
        native_http_wifi_connect(app->http, app->pending_ssid, app->input_buf);
        networks_rebuild(app);
        view_dispatcher_switch_to_view(app->view_dispatcher, ViewNetworks);
        break;
    }
}

static void start_text_input(
    HttpApp* app,
    EditField field,
    const char* header,
    const char* current,
    size_t buf_size) {
    app->edit_field = field;
    if(buf_size > sizeof(app->input_buf)) buf_size = sizeof(app->input_buf);
    strncpy(app->input_buf, current ? current : "", buf_size - 1);
    app->input_buf[buf_size - 1] = '\0';
    text_input_reset(app->text_input);
    text_input_set_header_text(app->text_input, header);
    text_input_set_minimum_length(app->text_input, 0); // allow clearing a field
    text_input_set_result_callback(
        app->text_input, text_input_done_cb, app, app->input_buf, buf_size, false);
    view_dispatcher_switch_to_view(app->view_dispatcher, ViewTextInput);
}

// ---------------------------------------------------------------------------
// Response rendering
// ---------------------------------------------------------------------------

static void show_response(HttpApp* app) {
    HttpState st = native_http_state(app->http);
    furi_string_reset(app->display);
    if(st == HttpStateDone) {
        furi_string_printf(
            app->display, "HTTP %d\n\n%s", native_http_status_code(app->http),
            native_http_response(app->http));
        if(native_http_response_truncated(app->http)) {
            furi_string_cat_str(app->display, "\n\n[truncated]");
        }
    } else {
        furi_string_printf(app->display, "Request failed\n\n%s", native_http_response(app->http));
    }
    text_box_reset(app->text_box);
    text_box_set_font(app->text_box, TextBoxFontText);
    text_box_set_text(app->text_box, furi_string_get_cstr(app->display));
    text_box_set_focus(app->text_box, TextBoxFocusStart);
    view_dispatcher_switch_to_view(app->view_dispatcher, ViewResponse);
}

static void show_info(HttpApp* app) {
    furi_string_reset(app->display);
    furi_string_cat_str(
        app->display,
        "HTTP Client\n\n"
        "Native on-device HTTP over the\n"
        "firmware's Wi-Fi (no companion\n"
        "board). HTTPS via the built-in\n"
        "cert bundle.\n\n"
        "1. Wi-Fi: scan, pick, connect.\n"
        "2. Request: set method, URL,\n"
        "   headers (Name: Value per\n"
        "   line) and body.\n"
        "3. Send, then view status +\n"
        "   response.\n\n"
        "Saved nets: " NET_FILE "\n"
        "License: MIT.");
    text_box_reset(app->text_box);
    text_box_set_font(app->text_box, TextBoxFontText);
    text_box_set_text(app->text_box, furi_string_get_cstr(app->display));
    text_box_set_focus(app->text_box, TextBoxFocusStart);
    view_dispatcher_switch_to_view(app->view_dispatcher, ViewResponse);
}

// ---------------------------------------------------------------------------
// Send
// ---------------------------------------------------------------------------

static void poll_timer_cb(void* context) {
    HttpApp* app = context;
    view_dispatcher_send_custom_event(app->view_dispatcher, EvtPoll);
}

static void do_send(HttpApp* app) {
    bool ok = native_http_request_start(
        app->http, app->method, app->url, app->headers, app->body);
    if(!ok) {
        // request_start already set an error message in the response buffer.
        show_response(app);
        return;
    }
    app->pending_op = OpSend;
    view_dispatcher_switch_to_view(app->view_dispatcher, ViewLoading);
    furi_timer_start(app->poll_timer, furi_ms_to_ticks(120));
}

// ---------------------------------------------------------------------------
// Config view callbacks
// ---------------------------------------------------------------------------

static void method_change_cb(VariableItem* item) {
    HttpApp* app = variable_item_get_context(item);
    uint8_t idx = variable_item_get_current_value_index(item);
    app->method = (HttpMethod)idx;
    variable_item_set_current_value_text(item, method_names[idx]);
}

static void config_enter_cb(void* context, uint32_t index) {
    HttpApp* app = context;
    switch(index) {
    case 0: // Wi-Fi
        networks_rebuild(app);
        view_dispatcher_switch_to_view(app->view_dispatcher, ViewNetworks);
        break;
    case 1: // Method — changed via left/right, OK does nothing
        break;
    case 2:
        start_text_input(app, FieldUrl, "URL (http:// or https://)", app->url, URL_CAP);
        break;
    case 3:
        start_text_input(app, FieldHeaders, "Headers: Name: Value", app->headers, HEADERS_CAP);
        break;
    case 4:
        start_text_input(app, FieldBody, "Body", app->body, BODY_CAP);
        break;
    case 5:
        do_send(app);
        break;
    default:
        break;
    }
}

// ---------------------------------------------------------------------------
// Main menu
// ---------------------------------------------------------------------------

static void menu_cb(void* context, uint32_t index) {
    HttpApp* app = context;
    switch(index) {
    case 0:
        networks_rebuild(app);
        view_dispatcher_switch_to_view(app->view_dispatcher, ViewNetworks);
        break;
    case 1:
        config_refresh(app);
        view_dispatcher_switch_to_view(app->view_dispatcher, ViewConfig);
        break;
    case 2:
        show_info(app);
        break;
    default:
        break;
    }
}

// ---------------------------------------------------------------------------
// Navigation + custom events
// ---------------------------------------------------------------------------

static uint32_t nav_to_menu(void* context) {
    UNUSED(context);
    return ViewMenu;
}

static uint32_t nav_from_networks(void* context) {
    HttpApp* app = context;
    config_refresh(app);
    return ViewConfig;
}

static uint32_t nav_from_textinput(void* context) {
    HttpApp* app = context;
    // Password entry belongs to the networks flow; others to config.
    return app->edit_field == FieldPassword ? ViewNetworks : ViewConfig;
}

static uint32_t nav_from_loading(void* context) {
    HttpApp* app = context;
    if(app->pending_op == OpSend) {
        native_http_request_abort(app->http);
        furi_timer_stop(app->poll_timer);
        app->pending_op = OpNone;
        return ViewConfig;
    }
    // Scanning: request cancel and drop the pending op so the late EvtScanDone
    // refreshes the list in place without yanking the view back.
    app->scan_cancel = true;
    app->pending_op = OpNone;
    return ViewNetworks;
}

static uint32_t nav_menu_exit(void* context) {
    UNUSED(context);
    return VIEW_NONE;
}

static bool custom_event_cb(void* context, uint32_t event) {
    HttpApp* app = context;
    if(event == EvtPoll) {
        HttpState st = native_http_state(app->http);
        if(st == HttpStateRunning) return true;
        furi_timer_stop(app->poll_timer);
        app->pending_op = OpNone;
        show_response(app);
        return true;
    }
    if(event == EvtScanDone) {
        bool was_scanning = app->pending_op == OpScan;
        app->pending_op = OpNone;
        networks_rebuild(app);
        // Only pull the user to the results if they're still waiting on the
        // scan; if they backed out of the loading screen, leave them be.
        if(was_scanning) {
            view_dispatcher_switch_to_view(app->view_dispatcher, ViewNetworks);
        }
        return true;
    }
    return false;
}

// ---------------------------------------------------------------------------
// App lifecycle
// ---------------------------------------------------------------------------

static HttpApp* http_app_alloc(void) {
    HttpApp* app = malloc(sizeof(HttpApp));
    memset(app, 0, sizeof(HttpApp));
    app->method = HttpMethodGet;
    app->display = furi_string_alloc();

    app->storage = furi_record_open(RECORD_STORAGE);
    app->http = native_http_alloc();
    native_http_wifi_start(app->http);
    nets_load(app);

    app->gui = furi_record_open(RECORD_GUI);
    app->view_dispatcher = view_dispatcher_alloc();
    view_dispatcher_set_event_callback_context(app->view_dispatcher, app);
    view_dispatcher_set_custom_event_callback(app->view_dispatcher, custom_event_cb);
    view_dispatcher_attach_to_gui(app->view_dispatcher, app->gui, ViewDispatcherTypeFullscreen);

    app->poll_timer = furi_timer_alloc(poll_timer_cb, FuriTimerTypePeriodic, app);

    // Main menu
    app->menu = submenu_alloc();
    submenu_set_header(app->menu, "HTTP Client");
    submenu_add_item(app->menu, "Wi-Fi Setup", 0, menu_cb, app);
    submenu_add_item(app->menu, "Request", 1, menu_cb, app);
    submenu_add_item(app->menu, "About", 2, menu_cb, app);
    view_set_previous_callback(submenu_get_view(app->menu), nav_menu_exit);
    view_dispatcher_add_view(app->view_dispatcher, ViewMenu, submenu_get_view(app->menu));

    // Networks
    app->networks = submenu_alloc();
    view_set_previous_callback(submenu_get_view(app->networks), nav_from_networks);
    view_dispatcher_add_view(app->view_dispatcher, ViewNetworks, submenu_get_view(app->networks));

    // Config
    app->config = variable_item_list_alloc();
    app->item_wifi = variable_item_list_add(app->config, "Wi-Fi", 1, NULL, app);
    app->item_method =
        variable_item_list_add(app->config, "Method", 4, method_change_cb, app);
    variable_item_set_current_value_index(app->item_method, 0);
    app->item_url = variable_item_list_add(app->config, "URL", 1, NULL, app);
    app->item_headers = variable_item_list_add(app->config, "Headers", 1, NULL, app);
    app->item_body = variable_item_list_add(app->config, "Body", 1, NULL, app);
    variable_item_list_add(app->config, "Send", 1, NULL, app);
    variable_item_list_set_enter_callback(app->config, config_enter_cb, app);
    view_set_previous_callback(variable_item_list_get_view(app->config), nav_to_menu);
    view_dispatcher_add_view(
        app->view_dispatcher, ViewConfig, variable_item_list_get_view(app->config));
    config_refresh(app);

    // Text input
    app->text_input = text_input_alloc();
    view_set_previous_callback(text_input_get_view(app->text_input), nav_from_textinput);
    view_dispatcher_add_view(
        app->view_dispatcher, ViewTextInput, text_input_get_view(app->text_input));

    // Loading
    app->loading = loading_alloc();
    view_set_previous_callback(loading_get_view(app->loading), nav_from_loading);
    view_dispatcher_add_view(app->view_dispatcher, ViewLoading, loading_get_view(app->loading));

    // Response + Info share the text box
    app->text_box = text_box_alloc();
    view_set_previous_callback(text_box_get_view(app->text_box), nav_to_menu);
    view_dispatcher_add_view(app->view_dispatcher, ViewResponse, text_box_get_view(app->text_box));

    return app;
}

static void http_app_free(HttpApp* app) {
    // Make sure no worker is still touching app state.
    if(app->poll_timer) {
        furi_timer_stop(app->poll_timer);
        furi_timer_free(app->poll_timer);
    }
    if(app->scan_thread) {
        app->scan_cancel = true;
        furi_thread_join(app->scan_thread);
        furi_thread_free(app->scan_thread);
    }
    native_http_free(app->http); // aborts + joins the HTTP worker

    view_dispatcher_remove_view(app->view_dispatcher, ViewMenu);
    view_dispatcher_remove_view(app->view_dispatcher, ViewNetworks);
    view_dispatcher_remove_view(app->view_dispatcher, ViewConfig);
    view_dispatcher_remove_view(app->view_dispatcher, ViewTextInput);
    view_dispatcher_remove_view(app->view_dispatcher, ViewLoading);
    view_dispatcher_remove_view(app->view_dispatcher, ViewResponse);

    submenu_free(app->menu);
    submenu_free(app->networks);
    variable_item_list_free(app->config);
    text_input_free(app->text_input);
    loading_free(app->loading);
    text_box_free(app->text_box);
    view_dispatcher_free(app->view_dispatcher);

    furi_record_close(RECORD_GUI);
    furi_record_close(RECORD_STORAGE);
    furi_string_free(app->display);
    free(app);
}

int32_t http_client_app(void* p) {
    UNUSED(p);
    HttpApp* app = http_app_alloc();
    view_dispatcher_switch_to_view(app->view_dispatcher, ViewMenu);
    view_dispatcher_run(app->view_dispatcher);
    http_app_free(app);
    return 0;
}
