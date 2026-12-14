/**
 * @file crash_record.h
 * What the panic handler keeps in RTC memory across the reboot, and how it
 * is written to /ext/crash.log afterwards. No ESP-IDF dependencies, so it
 * can be tested on the host.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define CRASH_RECORD_MAGIC      0x46333243u /* "F32C" */
#define CRASH_RECORD_MAX_FRAMES 12

typedef struct {
    uint32_t magic;
    uint32_t core;
    uint32_t pc;
    uint32_t uptime_ms;
    uint32_t bt[CRASH_RECORD_MAX_FRAMES];
    uint32_t bt_count;
    char reason[64];
    uint32_t check; /* over everything above; RTC memory is random after power-on */
} CrashRecord;

static inline uint32_t crash_record_sum(const CrashRecord* r) {
    const uint8_t* p = (const uint8_t*)r;
    uint32_t h = 2166136261u; /* FNV-1a */
    for(size_t i = 0; i < offsetof(CrashRecord, check); i++) {
        h = (h ^ p[i]) * 16777619u;
    }
    return h;
}

/* Called from the panic handler: no allocation, no locks. */
static inline void crash_record_begin(
    CrashRecord* r,
    uint32_t core,
    const char* reason,
    uint32_t pc,
    uint32_t uptime_ms) {
    memset(r, 0, sizeof(*r));
    r->core = core;
    r->pc = pc;
    r->uptime_ms = uptime_ms;
    if(reason) {
        size_t i = 0;
        for(; reason[i] && i < sizeof(r->reason) - 1; i++) r->reason[i] = reason[i];
        r->reason[i] = '\0';
    }
}

static inline void crash_record_add_frame(CrashRecord* r, uint32_t pc) {
    if(r->bt_count < CRASH_RECORD_MAX_FRAMES) r->bt[r->bt_count++] = pc;
}

static inline void crash_record_seal(CrashRecord* r) {
    r->magic = CRASH_RECORD_MAGIC;
    r->check = crash_record_sum(r);
}

static inline bool crash_record_valid(const CrashRecord* r) {
    return r->magic == CRASH_RECORD_MAGIC && r->bt_count <= CRASH_RECORD_MAX_FRAMES &&
           r->check == crash_record_sum(r);
}

/**
 * Format one log entry. r may be NULL for a reset with no panic record
 * (brownout, or a watchdog that reset the chip directly).
 *
 * @return length written, or 0 if it did not fit (nothing usable in out).
 */
static inline size_t crash_record_format(
    char* out,
    size_t sz,
    const CrashRecord* r,
    const char* reset_name,
    const char* fw_version,
    const char* board) {
    size_t n = 0;
#define CRASH_PUT(...)                                         \
    do {                                                       \
        int k = snprintf(out + n, sz - n, __VA_ARGS__);        \
        if(k < 0 || (size_t)k >= sz - n) return 0;             \
        n += (size_t)k;                                        \
    } while(0)
    if(sz == 0) return 0;
    CRASH_PUT("--- crash ---\nfw: %s (%s)\nreset: %s\n", fw_version, board, reset_name);
    if(r) {
        CRASH_PUT("reason: %s (core %lu)\n", r->reason, (unsigned long)r->core);
        CRASH_PUT("pc: 0x%08lx\n", (unsigned long)r->pc);
        if(r->bt_count) {
            CRASH_PUT("backtrace:");
            for(uint32_t i = 0; i < r->bt_count; i++) {
                CRASH_PUT(" 0x%08lx", (unsigned long)r->bt[i]);
            }
            CRASH_PUT("\n");
        }
        CRASH_PUT("uptime: %lu s\n", (unsigned long)(r->uptime_ms / 1000u));
    }
    CRASH_PUT("\n");
#undef CRASH_PUT
    return n;
}
