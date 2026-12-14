/* Host test for components/fw_ota/fw_ota_layout.h: self-update only on our
 * own two-slot table, never into another firmware's slot (Launcher). */
#include <assert.h>
#include <stdio.h>
#include "fw_ota_layout.h"

#define N(a) (sizeof(a) / sizeof((a)[0]))

int main(void) {
    /* partitions_ota_16mb.csv */
    const FwOtaAppPart own[] = {{0x10, "ota_0"}, {0x11, "ota_1"}};
    assert(fw_ota_layout_is_own(own, N(own), "ota_0"));
    assert(fw_ota_layout_is_own(own, N(own), "ota_1"));
    puts("PASS: own dual-slot table allows self-update from either slot");

    /* Launcher: its own app (test subtype) plus one OTA slot per firmware. */
    const FwOtaAppPart launcher[] = {{0x20, "launcher"}, {0x10, "bruce"}, {0x11, "flipper"}};
    assert(!fw_ota_layout_is_own(launcher, N(launcher), "flipper"));
    const FwOtaAppPart launcher_named[] = {{0x20, "app0"}, {0x10, "ota_0"}, {0x11, "ota_1"}};
    assert(!fw_ota_layout_is_own(launcher_named, N(launcher_named), "ota_1"));
    puts("PASS: Launcher tables are refused, whatever the slot names");

    const FwOtaAppPart three[] = {{0x10, "ota_0"}, {0x11, "ota_1"}, {0x12, "ota_2"}};
    assert(!fw_ota_layout_is_own(three, N(three), "ota_0"));
    const FwOtaAppPart single[] = {{0x00, "factory"}};
    assert(!fw_ota_layout_is_own(single, N(single), "factory"));
    const FwOtaAppPart swapped[] = {{0x11, "ota_0"}, {0x10, "ota_1"}};
    assert(!fw_ota_layout_is_own(swapped, N(swapped), "ota_0"));
    assert(!fw_ota_layout_is_own(own, N(own), "other"));
    assert(!fw_ota_layout_is_own(own, N(own), NULL));
    puts("PASS: other layouts and unknown running slots are refused");
    return 0;
}
