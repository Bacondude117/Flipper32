#pragma once

/* Project identity shown in About. The screen shows the project and its
 * author first, then the device this build runs on, then the version. */
#define FURI_ESP32_PROJECT_NAME   "Flipper32"
#define FURI_ESP32_PROJECT_AUTHOR "by Bacondude117"
#define FURI_ESP32_PROJECT_ORIGIN "based on Sor3nt's port"

#define FURI_ESP32_VERSION      "2.3.3"
#define FURI_ESP32_VERSION_NAME "Revival"
#define FURI_ESP32_VERSION_FULL FURI_ESP32_VERSION " - " FURI_ESP32_VERSION_NAME

/* Where Update Firmware looks for new releases (published to GitHub Pages by
 * CI). Firmware: <base>/<BOARD_ID>/latest/{version.txt,furi_esp32.bin}.
 * SD card:  <base>/sd/latest/{version.txt,files.txt,<files>}. */
#define FW_UPDATE_BASE_URL "https://bacondude117.github.io/Flipper32/release"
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
