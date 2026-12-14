/* Host test for main/crash_record.h (crash record kept in RTC memory). */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "crash_record.h"

int main(void) {
    CrashRecord r;
    memset(&r, 0xA5, sizeof(r)); /* RTC noinit memory is random after power-on */
    assert(!crash_record_valid(&r));

    crash_record_begin(&r, 1, "LoadProhibited", 0x42001234u, 123456u);
    crash_record_add_frame(&r, 0x42005678u);
    crash_record_add_frame(&r, 0x4037abcdu);
    crash_record_seal(&r);
    assert(crash_record_valid(&r));
    puts("PASS: sealed record is valid, random memory is not");

    char out[512];
    size_t n = crash_record_format(out, sizeof(out), &r, "PANIC", "2.1.5", "t-embed");
    assert(n > 0 && n < sizeof(out));
    assert(strstr(out, "reset: PANIC\n"));
    assert(strstr(out, "reason: LoadProhibited (core 1)\n"));
    assert(strstr(out, "pc: 0x42001234\n"));
    assert(strstr(out, "backtrace: 0x42005678 0x4037abcd\n"));
    assert(strstr(out, "uptime: 123 s\n"));
    assert(strstr(out, "fw: 2.1.5 (t-embed)\n"));
    puts("PASS: formats reason, pc, backtrace and uptime");

    /* Reset without a panic record (brownout, watchdog without panic). */
    n = crash_record_format(out, sizeof(out), NULL, "BROWNOUT", "2.1.5", "t-embed");
    assert(strstr(out, "reset: BROWNOUT\n") && !strstr(out, "pc:"));
    puts("PASS: reset without a record logs just the reason");

    /* Overlong reason is cut, frames are capped, a change breaks the seal. */
    char longr[200];
    memset(longr, 'x', sizeof(longr) - 1);
    longr[sizeof(longr) - 1] = 0;
    crash_record_begin(&r, 0, longr, 1, 0);
    for(int i = 0; i < 40; i++) crash_record_add_frame(&r, (uint32_t)i);
    crash_record_seal(&r);
    assert(r.bt_count == CRASH_RECORD_MAX_FRAMES);
    assert(strlen(r.reason) == sizeof(r.reason) - 1);
    r.pc ^= 1;
    assert(!crash_record_valid(&r));
    puts("PASS: bounded fields; a changed record is rejected");

    /* A tiny buffer truncates safely and reports it. */
    char tiny[16];
    crash_record_seal(&r);
    assert(crash_record_format(tiny, sizeof(tiny), &r, "PANIC", "2.1.5", "t-embed") == 0);
    puts("PASS: refuses to truncate");
    return 0;
}
