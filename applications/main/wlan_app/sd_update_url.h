/**
 * @file sd_update_url.h
 * Build the download URL for one SD card file. Kept free of ESP-IDF
 * dependencies so it can be tested on the host.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

/**
 * Write "<base>/<rel>" to out, percent-encoding everything in rel except
 * unreserved characters and '/'. Many SD files have spaces or brackets in
 * their names, which are not valid in a URL.
 *
 * @return false (and out is unusable) if the result does not fit.
 */
static inline bool
    sd_update_build_url(char* out, size_t out_sz, const char* base, const char* rel) {
    static const char hex[] = "0123456789ABCDEF";
    int n = snprintf(out, out_sz, "%s/", base);
    if(n < 0 || (size_t)n >= out_sz) return false;
    size_t pos = (size_t)n;
    for(const unsigned char* p = (const unsigned char*)rel; *p; p++) {
        unsigned char c = *p;
        bool keep = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                    c == '-' || c == '_' || c == '.' || c == '~' || c == '/';
        size_t need = keep ? 1 : 3;
        if(pos + need >= out_sz) return false;
        if(keep) {
            out[pos++] = (char)c;
        } else {
            out[pos++] = '%';
            out[pos++] = hex[c >> 4];
            out[pos++] = hex[c & 0x0F];
        }
    }
    out[pos] = '\0';
    return true;
}
