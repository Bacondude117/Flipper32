#pragma once

#include <esp_system.h>

/** Log the previous run's crash (if any) to /ext/crash.log once the SD card
 * is mounted. Call once at boot with esp_reset_reason(). */
void crash_log_on_boot(esp_reset_reason_t reason);
