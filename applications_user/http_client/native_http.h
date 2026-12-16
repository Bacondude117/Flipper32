// HTTP Client — native transport layer.
// Replaces the companion-ESP32 UART of jblanked's FlipperHTTP with the
// on-device Wi-Fi stack: wlan_hal (managed STA) + esp_http_client (streaming,
// HTTPS via the firmware cert bundle). All HTTP work runs on a dedicated
// worker thread so the GUI thread never blocks on the network / TLS handshake.
// License: MIT (Flipper32 contributors)
#pragma once

#include <furi.h>
#include "http_util.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    HttpMethodGet,
    HttpMethodPost,
    HttpMethodPut,
    HttpMethodDelete,
} HttpMethod;

typedef enum {
    HttpStateIdle, // no request in flight
    HttpStateRunning, // worker is performing a request
    HttpStateDone, // last request finished OK (response available)
    HttpStateError, // last request failed (response holds the error text)
} HttpState;

typedef struct NativeHttp NativeHttp;

NativeHttp* native_http_alloc(void);
void native_http_free(NativeHttp* h);

// ---- Wi-Fi (delegates to the firmware's managed STA) ----

/** Ensure the Wi-Fi STA stack is running (idempotent). */
bool native_http_wifi_start(NativeHttp* h);

/** Begin connecting to ssid/password (non-blocking; auto-reconnects until
 *  disconnect). Poll native_http_wifi_is_connected(). */
bool native_http_wifi_connect(NativeHttp* h, const char* ssid, const char* password);

void native_http_wifi_disconnect(NativeHttp* h);
bool native_http_wifi_is_connected(NativeHttp* h);

/** True if the most recent connection attempt failed authentication
 *  (wrong password), as opposed to AP-not-found / timeout. */
bool native_http_wifi_auth_failed(NativeHttp* h);

/** Copy the connected AP's SSID into out (size out_cap). Returns false if not
 *  connected. */
bool native_http_wifi_current_ssid(NativeHttp* h, char* out, size_t out_cap);

/** Format the station IPv4 address as dotted text into out. "0.0.0.0" if
 *  none. */
void native_http_wifi_ip(NativeHttp* h, char* out, size_t out_cap);

/** Synchronous scan (runs on the caller thread; the firmware serializes it on
 *  its Wi-Fi worker). Fills up to `max` unique SSID strings (<=32 bytes each)
 *  into `out`. Returns the count. `cancel` may be NULL; if provided, the scan
 *  aborts when it becomes true. */
int native_http_wifi_scan(
    NativeHttp* h,
    char out[][HTTP_SSID_CAP],
    int max,
    const volatile bool* cancel);

// ---- HTTP (async, one in flight) ----

/** Start a request on the worker thread. url/headers/body are copied; headers
 *  is "Name: Value" lines (may be NULL/empty); body may be NULL/empty.
 *  Returns false and sets the error state if a request is already running, the
 *  URL is invalid, headers are malformed, or Wi-Fi is not connected. */
bool native_http_request_start(
    NativeHttp* h,
    HttpMethod method,
    const char* url,
    const char* headers,
    const char* body);

/** Request the in-flight worker to stop early (safe to call anytime). */
void native_http_request_abort(NativeHttp* h);

HttpState native_http_state(NativeHttp* h);
int native_http_status_code(NativeHttp* h); // HTTP code, valid after Done

/** The response body (Done) or the error message (Error), NUL-terminated.
 *  Valid only while the returned state is Done/Error and until the next
 *  request start. Never NULL. */
const char* native_http_response(NativeHttp* h);
size_t native_http_response_len(NativeHttp* h);

/** True if the response was truncated to the in-RAM cap. */
bool native_http_response_truncated(NativeHttp* h);

#ifdef __cplusplus
}
#endif
