#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <strings.h>

/* Plain-text files the Archive can open with "Show". */
static inline bool archive_is_text_extension(const char* ext) {
    static const char* const exts[] = {".txt", ".md", ".log", ".csv"};
    for(size_t i = 0; i < sizeof(exts) / sizeof(exts[0]); i++) {
        if(strcasecmp(ext, exts[i]) == 0) return true;
    }
    return false;
}

/* Where to start reading so that at most `cap` bytes are shown. Large files
 * show their end, which is where logs keep their newest lines. */
static inline size_t archive_text_read_offset(size_t file_size, size_t cap) {
    return file_size > cap ? file_size - cap : 0;
}

/* Make file bytes safe for the text scroll widget, in place, and return the new
 * length. When the read started mid-file, the partial first line is dropped.
 * ESC would be read as a widget control code and NUL would end the string. */
static inline size_t archive_text_clean(uint8_t* buf, size_t len, bool mid_file) {
    size_t start = 0;
    if(mid_file) {
        while(start < len && buf[start] != '\n')
            start++;
        if(start < len) start++;
    }
    size_t out = 0;
    for(size_t i = start; i < len; i++) {
        uint8_t c = buf[i];
        if(c == '\r') continue;
        if(c == '\t') c = ' ';
        else if(c == 0x1B || c == '\0')
            c = '?';
        buf[out++] = c;
    }
    return out;
}
