/* Minimal Furi stub for the Bad USB HID host test. furi_assert is compiled
 * out exactly like a release firmware build, so NULL handling is exercised
 * the way it runs on the device. */
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define UNUSED(x)        ((void)(x))
#define furi_assert(x)   ((void)0)
#define FURI_LOG_E(...)  ((void)0)
#define FURI_LOG_W(...)  ((void)0)
#define FURI_LOG_I(...)  ((void)0)
#define RECORD_BT        "bt"
#define APP_DATA_PATH(p) "/ext/apps_data/bad_usb/" p

void* furi_record_open(const char* name);
void furi_record_close(const char* name);
void furi_delay_ms(uint32_t ms);
