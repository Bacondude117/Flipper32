/**
 * Crash log: the panic handler stores the reason, PC and backtrace in RTC
 * memory (it survives the reboot). After the next boot a thread waits for the
 * SD card and appends an entry to /ext/crash.log, together with resets that
 * leave no record (brownout, watchdog). Decode addresses with the release's
 * furi_esp32.elf: xtensa-esp32s3-elf-addr2line -pfiaC -e furi_esp32.elf <pc>...
 */
#include "crash_log.h"
#include "crash_record.h"

#include <furi.h>
#include <board.h>
#include <storage/storage.h>
#include <toolbox/fw_version.h>

#include <esp_attr.h>
#include <esp_timer.h>
#include <esp_private/panic_internal.h>
#if CONFIG_IDF_TARGET_ARCH_XTENSA
#include <esp_debug_helpers.h>
#include <esp_cpu_utils.h>
#include <freertos/xtensa_context.h>
#elif CONFIG_IDF_TARGET_ARCH_RISCV
#include <riscv/rvruntime-frames.h>
#endif

#define TAG "CrashLog"

#define CRASH_LOG_PATH     "/ext/crash.log"
#define CRASH_LOG_OLD_PATH "/ext/crash.old.log"
#define CRASH_LOG_MAX_SIZE (32 * 1024)

static RTC_NOINIT_ATTR CrashRecord crash_record;

/* Linked in with -Wl,--wrap=esp_panic_handler (main/CMakeLists.txt). Runs in
 * panic context: only plain memory writes, then the normal handler. */
void __real_esp_panic_handler(panic_info_t* info);

void IRAM_ATTR __wrap_esp_panic_handler(panic_info_t* info) {
    uint32_t pc = (uint32_t)(uintptr_t)info->addr;
    crash_record_begin(
        &crash_record,
        (uint32_t)info->core,
        info->reason,
        pc,
        (uint32_t)(esp_timer_get_time() / 1000));
#if CONFIG_IDF_TARGET_ARCH_XTENSA
    if(info->frame) {
        const XtExcFrame* f = info->frame;
        esp_backtrace_frame_t frame = {
            .pc = f->pc, .sp = f->a1, .next_pc = f->a0, .exc_frame = (void*)f};
        crash_record.pc = esp_cpu_process_stack_pc(frame.pc);
        crash_record_add_frame(&crash_record, crash_record.pc);
        while(crash_record.bt_count < CRASH_RECORD_MAX_FRAMES && frame.next_pc &&
              esp_backtrace_get_next_frame(&frame)) {
            crash_record_add_frame(&crash_record, esp_cpu_process_stack_pc(frame.pc));
        }
    }
#elif CONFIG_IDF_TARGET_ARCH_RISCV
    if(info->frame) {
        const RvExcFrame* f = info->frame;
        crash_record.pc = f->mepc;
        crash_record_add_frame(&crash_record, f->mepc);
        crash_record_add_frame(&crash_record, f->ra); /* caller */
    }
#endif
    crash_record_seal(&crash_record);
    __real_esp_panic_handler(info);
}

static const char* crash_log_reset_name(esp_reset_reason_t r) {
    switch(r) {
    case ESP_RST_PANIC:
        return "PANIC";
    case ESP_RST_INT_WDT:
        return "INT_WDT";
    case ESP_RST_TASK_WDT:
        return "TASK_WDT";
    case ESP_RST_WDT:
        return "WDT";
    case ESP_RST_BROWNOUT:
        return "BROWNOUT";
    default:
        return NULL; /* normal start: nothing to log */
    }
}

static void crash_log_append(Storage* storage, const char* text, size_t len) {
    FileInfo fi;
    if(storage_common_stat(storage, CRASH_LOG_PATH, &fi) == FSE_OK &&
       fi.size > CRASH_LOG_MAX_SIZE) {
        storage_common_remove(storage, CRASH_LOG_OLD_PATH);
        storage_common_rename(storage, CRASH_LOG_PATH, CRASH_LOG_OLD_PATH);
    }
    File* f = storage_file_alloc(storage);
    if(storage_file_open(f, CRASH_LOG_PATH, FSAM_WRITE, FSOM_OPEN_APPEND)) {
        storage_file_write(f, text, len);
        storage_file_close(f);
    } else {
        FURI_LOG_W(TAG, "Cannot open " CRASH_LOG_PATH);
    }
    storage_file_free(f);
}

typedef struct {
    esp_reset_reason_t reason;
    CrashRecord record;
    bool have_record;
} CrashLogJob;

static int32_t crash_log_thread(void* ctx) {
    CrashLogJob* job = ctx;
    Storage* storage = furi_record_open(RECORD_STORAGE);
    /* The card is mounted shortly after boot; give up after 30 s. */
    for(int i = 0; i < 60 && storage_sd_status(storage) != FSE_OK; i++) furi_delay_ms(500);

    if(storage_sd_status(storage) == FSE_OK) {
        char text[512];
        size_t n = crash_record_format(
            text,
            sizeof(text),
            job->have_record ? &job->record : NULL,
            crash_log_reset_name(job->reason),
            FURI_ESP32_VERSION,
            BOARD_ID);
        if(n) crash_log_append(storage, text, n);
        FURI_LOG_I(TAG, "Logged %s to " CRASH_LOG_PATH, crash_log_reset_name(job->reason));
    } else {
        FURI_LOG_W(TAG, "No SD card, crash not logged");
    }
    furi_record_close(RECORD_STORAGE);
    free(job);
    return 0;
}

void crash_log_on_boot(esp_reset_reason_t reason) {
    bool have = crash_record_valid(&crash_record);
    CrashRecord copy = crash_record;
    crash_record.magic = 0; /* report each crash once */

    if(!crash_log_reset_name(reason)) return;
    if(have) {
        FURI_LOG_W(
            TAG,
            "Previous run crashed: %s at 0x%08lx",
            copy.reason,
            (unsigned long)copy.pc);
    }

    CrashLogJob* job = malloc(sizeof(CrashLogJob));
    job->reason = reason;
    job->record = copy;
    job->have_record = have;
    FuriThread* t = furi_thread_alloc_ex("CrashLog", 4096, crash_log_thread, job);
    furi_thread_set_appid(t, "crash_log");
    furi_thread_start(t);
    /* Not joined: the scrubber ends the task when it returns. The small
     * FuriThread struct stays allocated, once per boot after a crash. */
}
