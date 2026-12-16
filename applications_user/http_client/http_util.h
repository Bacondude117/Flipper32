// HTTP Client — pure helper logic (no Furi / no ESP-IDF deps).
// Split out so it can be exercised under ASan/UBSan on the host.
// License: MIT (Flipper32 contributors)
#pragma once

#include <stddef.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#define HTTP_SSID_CAP 33 // 32 bytes + NUL
#define HTTP_PW_CAP   65 // 63 bytes (WPA max) + NUL, rounded up
#define HTTP_HDR_NAME_CAP  64
#define HTTP_HDR_VALUE_CAP 256

typedef struct {
    char ssid[HTTP_SSID_CAP];
    char pw[HTTP_PW_CAP];
} HttpNetEntry;

typedef struct {
    char name[HTTP_HDR_NAME_CAP];
    char value[HTTP_HDR_VALUE_CAP];
} HttpHeader;

/** Validate a request URL. Accepts only http:// or https:// (scheme
 *  case-insensitive) followed by at least one host character, with no spaces
 *  or control bytes anywhere. Returns true if usable. */
bool http_url_is_valid(const char* url);

/** Parse "Name: Value" header lines separated by '\n' (trailing '\r'
 *  tolerated). Blank lines are skipped. Leading/trailing spaces are trimmed
 *  from name and value. A non-blank line without a ':' or with an empty name
 *  is malformed. Over-long name/value is malformed (never truncated silently).
 *  @return number of headers (0..max) on success, or -1 if malformed / too
 *          many for `max`. */
int http_headers_parse(const char* s, HttpHeader* out, int max);

/** Deserialize the saved-network list. Format is a concatenation of records,
 *  each: <decimal ssid_len> ':' <ssid bytes> <decimal pw_len> ':' <pw bytes>.
 *  Length-prefixing makes any byte (spaces, colons, newlines) in SSID/password
 *  safe. Rejects (returns -1) over-long fields or a truncated/garbled stream.
 *  @return entry count (0..max), or -1 on malformed input / overflow of max. */
int http_netlist_parse(const char* data, size_t len, HttpNetEntry* out, int max);

/** Serialize the saved-network list into `out` (length-prefixed, see above).
 *  @return bytes written, or 0 if it would not fit in out_cap (nothing
 *          written in that case). A count of 0 writes 0 bytes and returns 0,
 *          which callers treat as "empty file" (distinguish via n==0). */
size_t http_netlist_serialize(const HttpNetEntry* e, int n, char* out, size_t out_cap);

#ifdef __cplusplus
}
#endif
