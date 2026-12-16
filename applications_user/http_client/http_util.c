// HTTP Client — pure helper logic. See http_util.h. License: MIT.
#include "http_util.h"
#include <string.h>

static bool is_space(char c) {
    return c == ' ' || c == '\t';
}

// Bounded string length (avoids relying on POSIX strnlen under -std=c17).
static size_t bounded_len(const char* s, size_t cap) {
    size_t i = 0;
    while(i < cap && s[i] != '\0') i++;
    return i;
}

bool http_url_is_valid(const char* url) {
    if(!url) return false;
    size_t n = strlen(url);
    if(n < 8) return false; // shortest useful: http://x
    size_t host_start;
    // Case-insensitive scheme match.
    if(n >= 7 && (url[0] == 'h' || url[0] == 'H') && (url[1] == 't' || url[1] == 'T') &&
       (url[2] == 't' || url[2] == 'T') && (url[3] == 'p' || url[3] == 'P') && url[4] == ':' &&
       url[5] == '/' && url[6] == '/') {
        host_start = 7;
    } else if(
        n >= 8 && (url[0] == 'h' || url[0] == 'H') && (url[1] == 't' || url[1] == 'T') &&
        (url[2] == 't' || url[2] == 'T') && (url[3] == 'p' || url[3] == 'P') &&
        (url[4] == 's' || url[4] == 'S') && url[5] == ':' && url[6] == '/' && url[7] == '/') {
        host_start = 8;
    } else {
        return false;
    }
    // Must have at least one host char that is not '/'.
    if(url[host_start] == '\0' || url[host_start] == '/') return false;
    // No spaces or control bytes anywhere.
    for(size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)url[i];
        if(c <= 0x20 || c == 0x7f) return false;
    }
    return true;
}

// Trim leading/trailing spaces/tabs from [*p, *p+*len) in place (by moving
// pointer and shrinking length).
static void trim(const char** p, size_t* len) {
    const char* s = *p;
    size_t l = *len;
    while(l > 0 && is_space(s[0])) {
        s++;
        l--;
    }
    while(l > 0 && is_space(s[l - 1])) {
        l--;
    }
    *p = s;
    *len = l;
}

int http_headers_parse(const char* s, HttpHeader* out, int max) {
    if(!s) return 0;
    if(max < 0) return -1;
    int count = 0;
    const char* p = s;
    while(*p) {
        // Find end of line.
        const char* nl = p;
        while(*nl && *nl != '\n') nl++;
        size_t linelen = (size_t)(nl - p);
        // Drop trailing '\r'.
        if(linelen > 0 && p[linelen - 1] == '\r') linelen--;

        const char* line = p;
        size_t ll = linelen;
        trim(&line, &ll);
        if(ll == 0) {
            // blank line: skip
            if(*nl == '\0') break;
            p = nl + 1;
            continue;
        }
        // Find ':'.
        size_t colon = (size_t)-1;
        for(size_t i = 0; i < ll; i++) {
            if(line[i] == ':') {
                colon = i;
                break;
            }
        }
        if(colon == (size_t)-1) return -1; // no colon on a non-blank line

        const char* name = line;
        size_t namelen = colon;
        const char* val = line + colon + 1;
        size_t vallen = ll - colon - 1;
        trim(&name, &namelen);
        trim(&val, &vallen);
        if(namelen == 0) return -1; // empty header name
        if(namelen >= HTTP_HDR_NAME_CAP) return -1;
        if(vallen >= HTTP_HDR_VALUE_CAP) return -1;
        if(count >= max) return -1; // too many

        memcpy(out[count].name, name, namelen);
        out[count].name[namelen] = '\0';
        memcpy(out[count].value, val, vallen);
        out[count].value[vallen] = '\0';
        count++;

        if(*nl == '\0') break;
        p = nl + 1;
    }
    return count;
}

// Read a decimal length up to a ':' terminator. Advances *pos past the ':'.
// Returns false on: no digits, overflow, missing ':', or out-of-range vs limit.
static bool read_len(const char* d, size_t len, size_t* pos, size_t limit, size_t* out) {
    size_t i = *pos;
    if(i >= len) return false;
    size_t v = 0;
    size_t digits = 0;
    while(i < len && d[i] >= '0' && d[i] <= '9') {
        v = v * 10 + (size_t)(d[i] - '0');
        if(v > limit) return false; // bounded, prevents overflow too (limit small)
        i++;
        digits++;
    }
    if(digits == 0) return false;
    if(i >= len || d[i] != ':') return false;
    i++; // skip ':'
    *pos = i;
    *out = v;
    return true;
}

int http_netlist_parse(const char* data, size_t len, HttpNetEntry* out, int max) {
    if(max < 0) return -1;
    if(!data || len == 0) return 0;
    int count = 0;
    size_t pos = 0;
    while(pos < len) {
        size_t slen = 0, plen = 0;
        if(!read_len(data, len, &pos, HTTP_SSID_CAP - 1, &slen)) return -1;
        if(pos + slen > len) return -1;
        const char* sptr = data + pos;
        pos += slen;
        if(!read_len(data, len, &pos, HTTP_PW_CAP - 1, &plen)) return -1;
        if(pos + plen > len) return -1;
        const char* pptr = data + pos;
        pos += plen;

        if(count >= max) return -1;
        memcpy(out[count].ssid, sptr, slen);
        out[count].ssid[slen] = '\0';
        memcpy(out[count].pw, pptr, plen);
        out[count].pw[plen] = '\0';
        count++;
    }
    return count;
}

// Append a decimal number to out at *w (bounded). Returns false if no room.
static bool emit_num(char* out, size_t cap, size_t* w, size_t v) {
    char tmp[24];
    int t = 0;
    if(v == 0) {
        tmp[t++] = '0';
    } else {
        while(v > 0 && t < (int)sizeof(tmp)) {
            tmp[t++] = (char)('0' + (v % 10));
            v /= 10;
        }
    }
    if(*w + (size_t)t >= cap) return false;
    for(int i = t - 1; i >= 0; i--) out[(*w)++] = tmp[i];
    return true;
}

static bool emit_bytes(char* out, size_t cap, size_t* w, const char* src, size_t n) {
    if(*w + n > cap) return false;
    memcpy(out + *w, src, n);
    *w += n;
    return true;
}

size_t http_netlist_serialize(const HttpNetEntry* e, int n, char* out, size_t out_cap) {
    if(n <= 0 || !e || !out) return 0;
    size_t w = 0;
    for(int i = 0; i < n; i++) {
        size_t slen = bounded_len(e[i].ssid, HTTP_SSID_CAP - 1);
        size_t plen = bounded_len(e[i].pw, HTTP_PW_CAP - 1);
        if(!emit_num(out, out_cap, &w, slen)) return 0;
        if(w >= out_cap) return 0;
        out[w++] = ':';
        if(!emit_bytes(out, out_cap, &w, e[i].ssid, slen)) return 0;
        if(!emit_num(out, out_cap, &w, plen)) return 0;
        if(w >= out_cap) return 0;
        out[w++] = ':';
        if(!emit_bytes(out, out_cap, &w, e[i].pw, plen)) return 0;
    }
    return w;
}
