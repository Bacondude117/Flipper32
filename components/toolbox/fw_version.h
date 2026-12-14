#pragma once

/* Project identity shown in About. The screen shows the project and its
 * author first, then the device this build runs on, then the version. */
#define FURI_ESP32_PROJECT_NAME   "Flipper-Zero-ESP32-Port"
#define FURI_ESP32_PROJECT_AUTHOR "by Sor3nt"

#define FURI_ESP32_VERSION      "2.1.2"
#define FURI_ESP32_VERSION_NAME "Revival"
#define FURI_ESP32_VERSION_FULL FURI_ESP32_VERSION " - " FURI_ESP32_VERSION_NAME
/* Compare dotted version strings numerically ("2.10.0" > "2.9.1").
 * Returns <0, 0 or >0 like strcmp. Missing parts count as 0 and any
 * suffix after the numbers ("2.1.0-rc1") is ignored. */
static inline int fw_version_cmp(const char* a, const char* b) {
    for(int i = 0; i < 3; i++) {
        long va = 0, vb = 0;
        while(*a >= '0' && *a <= '9') va = va * 10 + (*a++ - '0');
        while(*b >= '0' && *b <= '9') vb = vb * 10 + (*b++ - '0');
        if(va != vb) return va < vb ? -1 : 1;
        if(*a == '.') a++;
        if(*b == '.') b++;
    }
    return 0;
}
