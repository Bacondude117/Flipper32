// HTTP Client — native transport layer. See native_http.h. License: MIT.
#include "native_http.h"

#include <furi_hal.h>
#include <wifi/wlan_hal.h>
#include <esp_wifi.h>
#include <esp_http_client.h>
#include <esp_crt_bundle.h>
#include <string.h>
#include <stdio.h>

#define TAG "HttpClient"

#define URL_CAP     512
#define HEADERS_CAP 512
#define BODY_CAP    1024
#define RESP_CAP    (16 * 1024)
#define MAX_HEADERS 16
#define READ_CHUNK  512
#define HTTP_TIMEOUT_MS 15000
#define WORKER_STACK 10240

// Bounded string length (strnlen is not in the FAP API table).
static size_t bounded_len(const char* s, size_t cap) {
    size_t i = 0;
    while(i < cap && s[i] != '\0') i++;
    return i;
}

struct NativeHttp {
    FuriThread* worker; // current request worker (NULL when none created yet)
    FuriMutex* lock; // guards resp buffer + status_code + truncated handoff

    volatile HttpState state;
    volatile bool abort_flag;

    int status_code;
    char* resp; // RESP_CAP+1 bytes
    size_t resp_len;
    bool truncated;

    // request parameters (owned by worker once started)
    HttpMethod method;
    char url[URL_CAP];
    char headers[HEADERS_CAP];
    char body[BODY_CAP];
};

NativeHttp* native_http_alloc(void) {
    NativeHttp* h = malloc(sizeof(NativeHttp));
    memset(h, 0, sizeof(NativeHttp));
    h->lock = furi_mutex_alloc(FuriMutexTypeNormal);
    h->resp = malloc(RESP_CAP + 1);
    h->resp[0] = '\0';
    h->resp_len = 0;
    h->state = HttpStateIdle;
    return h;
}

// Join and free any finished/aborted worker thread.
static void reap_worker(NativeHttp* h) {
    if(h->worker) {
        furi_thread_join(h->worker);
        furi_thread_free(h->worker);
        h->worker = NULL;
    }
}

void native_http_free(NativeHttp* h) {
    if(!h) return;
    h->abort_flag = true;
    reap_worker(h);
    if(h->resp) free(h->resp);
    if(h->lock) furi_mutex_free(h->lock);
    free(h);
}

// ---- Wi-Fi ----

bool native_http_wifi_start(NativeHttp* h) {
    UNUSED(h);
    return wlan_hal_start();
}

bool native_http_wifi_connect(NativeHttp* h, const char* ssid, const char* password) {
    UNUSED(h);
    if(!wlan_hal_start()) return false;
    return wlan_hal_connect(ssid, (password && password[0]) ? password : NULL, NULL, 0);
}

void native_http_wifi_disconnect(NativeHttp* h) {
    UNUSED(h);
    wlan_hal_disconnect();
}

bool native_http_wifi_is_connected(NativeHttp* h) {
    UNUSED(h);
    return wlan_hal_is_connected();
}

bool native_http_wifi_auth_failed(NativeHttp* h) {
    UNUSED(h);
    return wlan_hal_last_fail_is_auth();
}

bool native_http_wifi_current_ssid(NativeHttp* h, char* out, size_t out_cap) {
    UNUSED(h);
    if(!out || out_cap == 0) return false;
    wifi_ap_record_t rec;
    memset(&rec, 0, sizeof(rec));
    if(!wlan_hal_get_connected_ap(&rec)) {
        out[0] = '\0';
        return false;
    }
    // rec.ssid is a uint8_t[33], NUL-terminated by the driver.
    size_t n = bounded_len((const char*)rec.ssid, sizeof(rec.ssid));
    if(n >= out_cap) n = out_cap - 1;
    memcpy(out, rec.ssid, n);
    out[n] = '\0';
    return true;
}

void native_http_wifi_ip(NativeHttp* h, char* out, size_t out_cap) {
    UNUSED(h);
    if(!out || out_cap == 0) return;
    uint32_t ip = wlan_hal_get_own_ip(); // network byte order
    snprintf(
        out,
        out_cap,
        "%u.%u.%u.%u",
        (unsigned)(ip & 0xff),
        (unsigned)((ip >> 8) & 0xff),
        (unsigned)((ip >> 16) & 0xff),
        (unsigned)((ip >> 24) & 0xff));
}

int native_http_wifi_scan(
    NativeHttp* h,
    char out[][HTTP_SSID_CAP],
    int max,
    const volatile bool* cancel) {
    UNUSED(h);
    if(max <= 0) return 0;
    if(!wlan_hal_start()) return 0;

    wifi_ap_record_t* recs = NULL;
    uint16_t count = 0;
    wlan_hal_scan_cancellable(&recs, &count, (uint16_t)max, cancel);
    if(!recs) return 0;

    int n = 0;
    for(uint16_t i = 0; i < count && n < max; i++) {
        char ssid[HTTP_SSID_CAP];
        size_t l = bounded_len((const char*)recs[i].ssid, sizeof(recs[i].ssid));
        if(l == 0) continue; // skip hidden
        if(l >= HTTP_SSID_CAP) l = HTTP_SSID_CAP - 1;
        memcpy(ssid, recs[i].ssid, l);
        ssid[l] = '\0';
        // de-duplicate (scan can list the same SSID on multiple channels)
        bool dup = false;
        for(int j = 0; j < n; j++) {
            if(strcmp(out[j], ssid) == 0) {
                dup = true;
                break;
            }
        }
        if(dup) continue;
        memcpy(out[n], ssid, l + 1);
        n++;
    }
    free(recs);
    return n;
}

// ---- HTTP worker ----

static esp_http_client_method_t map_method(HttpMethod m) {
    switch(m) {
    case HttpMethodPost:
        return HTTP_METHOD_POST;
    case HttpMethodPut:
        return HTTP_METHOD_PUT;
    case HttpMethodDelete:
        return HTTP_METHOD_DELETE;
    case HttpMethodGet:
    default:
        return HTTP_METHOD_GET;
    }
}

static void resp_set_error(NativeHttp* h, const char* msg) {
    furi_mutex_acquire(h->lock, FuriWaitForever);
    size_t n = strlen(msg);
    if(n > RESP_CAP) n = RESP_CAP;
    memcpy(h->resp, msg, n);
    h->resp[n] = '\0';
    h->resp_len = n;
    furi_mutex_release(h->lock);
}

static void resp_append(NativeHttp* h, const char* data, size_t len) {
    furi_mutex_acquire(h->lock, FuriWaitForever);
    size_t room = RESP_CAP - h->resp_len;
    if(len > room) {
        len = room;
        h->truncated = true;
    }
    if(len > 0) {
        memcpy(h->resp + h->resp_len, data, len);
        h->resp_len += len;
        h->resp[h->resp_len] = '\0';
    }
    furi_mutex_release(h->lock);
}

static int32_t http_worker(void* ctx) {
    NativeHttp* h = ctx;

    esp_http_client_config_t cfg = {
        .url = h->url,
        .method = map_method(h->method),
        .crt_bundle_attach = esp_crt_bundle_attach,
        .timeout_ms = HTTP_TIMEOUT_MS,
        .buffer_size = 1024,
        .buffer_size_tx = 1024,
    };

    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if(!client) {
        resp_set_error(h, "Failed to init HTTP client");
        h->state = HttpStateError;
        return 0;
    }

    // Apply user headers (already validated as parseable before start).
    HttpHeader hdrs[MAX_HEADERS];
    int nh = http_headers_parse(h->headers, hdrs, MAX_HEADERS);
    for(int i = 0; i < nh; i++) {
        esp_http_client_set_header(client, hdrs[i].name, hdrs[i].value);
    }

    size_t blen = strlen(h->body);
    esp_err_t err = esp_http_client_open(client, blen);
    if(err != ESP_OK) {
        resp_set_error(h, "Connection failed");
        h->state = HttpStateError;
        esp_http_client_cleanup(client);
        return 0;
    }

    if(blen > 0) {
        int wr = esp_http_client_write(client, h->body, blen);
        if(wr < 0 || (size_t)wr != blen) {
            resp_set_error(h, "Failed to send body");
            h->state = HttpStateError;
            esp_http_client_close(client);
            esp_http_client_cleanup(client);
            return 0;
        }
    }

    esp_http_client_fetch_headers(client); // content-length ignored (chunked ok)
    h->status_code = esp_http_client_get_status_code(client);

    bool read_error = false;
    char tmp[READ_CHUNK];
    while(!h->abort_flag) {
        int r = esp_http_client_read(client, tmp, sizeof(tmp));
        if(r < 0) {
            read_error = true;
            break;
        }
        if(r == 0) {
            // 0 means either complete, or the peer closed. Either way, stop.
            break;
        }
        resp_append(h, tmp, (size_t)r);
    }

    esp_http_client_close(client);
    esp_http_client_cleanup(client);

    if(h->abort_flag) {
        resp_set_error(h, "Aborted");
        h->state = HttpStateError;
    } else if(read_error) {
        resp_set_error(h, "Error reading response");
        h->state = HttpStateError;
    } else {
        h->state = HttpStateDone;
    }
    return 0;
}

bool native_http_request_start(
    NativeHttp* h,
    HttpMethod method,
    const char* url,
    const char* headers,
    const char* body) {
    if(!h) return false;
    if(h->state == HttpStateRunning) return false;

    // A previous worker may have finished but not been reaped yet.
    reap_worker(h);

    if(!url || !http_url_is_valid(url) || strlen(url) >= URL_CAP) {
        resp_set_error(h, "Invalid URL");
        h->state = HttpStateError;
        return false;
    }
    if(headers && strlen(headers) >= HEADERS_CAP) {
        resp_set_error(h, "Headers too long");
        h->state = HttpStateError;
        return false;
    }
    {
        HttpHeader probe[MAX_HEADERS];
        if(http_headers_parse(headers ? headers : "", probe, MAX_HEADERS) < 0) {
            resp_set_error(h, "Malformed headers");
            h->state = HttpStateError;
            return false;
        }
    }
    if(body && strlen(body) >= BODY_CAP) {
        resp_set_error(h, "Body too long");
        h->state = HttpStateError;
        return false;
    }
    if(!wlan_hal_is_connected()) {
        resp_set_error(h, "Wi-Fi not connected");
        h->state = HttpStateError;
        return false;
    }

    // Latch request parameters.
    h->method = method;
    strncpy(h->url, url, URL_CAP - 1);
    h->url[URL_CAP - 1] = '\0';
    h->headers[0] = '\0';
    if(headers) {
        strncpy(h->headers, headers, HEADERS_CAP - 1);
        h->headers[HEADERS_CAP - 1] = '\0';
    }
    h->body[0] = '\0';
    if(body) {
        strncpy(h->body, body, BODY_CAP - 1);
        h->body[BODY_CAP - 1] = '\0';
    }

    // Reset response state.
    furi_mutex_acquire(h->lock, FuriWaitForever);
    h->resp[0] = '\0';
    h->resp_len = 0;
    h->truncated = false;
    h->status_code = 0;
    furi_mutex_release(h->lock);

    h->abort_flag = false;
    h->state = HttpStateRunning;

    h->worker = furi_thread_alloc_ex("HttpWorker", WORKER_STACK, http_worker, h);
    furi_thread_start(h->worker);
    return true;
}

void native_http_request_abort(NativeHttp* h) {
    if(h) h->abort_flag = true;
}

HttpState native_http_state(NativeHttp* h) {
    return h ? h->state : HttpStateIdle;
}

int native_http_status_code(NativeHttp* h) {
    return h ? h->status_code : 0;
}

const char* native_http_response(NativeHttp* h) {
    return (h && h->resp) ? h->resp : "";
}

size_t native_http_response_len(NativeHttp* h) {
    return h ? h->resp_len : 0;
}

bool native_http_response_truncated(NativeHttp* h) {
    return h ? h->truncated : false;
}
