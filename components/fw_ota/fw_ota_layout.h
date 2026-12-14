/**
 * @file fw_ota_layout.h
 * Decide whether self-update is safe on the partition table we booted from.
 * Host-testable (no ESP-IDF includes).
 *
 * esp_ota_get_next_update_partition() returns "the OTA slot after the running
 * one". On our own table (partitions_ota_16mb.csv) that is the spare slot.
 * Under bmorcelli's Launcher every installed firmware has its own OTA slot, so
 * the next slot holds another firmware (e.g. Bruce): flashing it would erase
 * that firmware. Only our exact two-slot table counts.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <string.h>

typedef struct {
    unsigned subtype; /* esp_partition_subtype_t of an APP partition */
    const char* label;
} FwOtaAppPart;

static inline bool fw_ota_layout_is_own(
    const FwOtaAppPart* apps,
    size_t count,
    const char* running_label) {
    if(count != 2 || !running_label) return false;
    bool have0 = false, have1 = false;
    for(size_t i = 0; i < count; i++) {
        const char* l = apps[i].label ? apps[i].label : "";
        if(apps[i].subtype == 0x10 && strcmp(l, "ota_0") == 0) have0 = true;
        else if(apps[i].subtype == 0x11 && strcmp(l, "ota_1") == 0) have1 = true;
        else return false; /* any other app partition: not our table */
    }
    return have0 && have1 &&
           (strcmp(running_label, "ota_0") == 0 || strcmp(running_label, "ota_1") == 0);
}
