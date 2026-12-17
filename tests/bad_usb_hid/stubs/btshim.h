#pragma once
#include <furi_hal.h>
#include <furi_ble/profile_interface.h>
typedef struct Bt Bt;
typedef enum { BtStatusUnavailable, BtStatusOff, BtStatusAdvertising, BtStatusConnected } BtStatus;
typedef void (*BtStatusChangedCallback)(BtStatus status, void* context);
void bt_disconnect(Bt* bt);
bool bt_is_enabled(Bt* bt);
void bt_start_stack(Bt* bt);
void bt_keys_storage_set_storage_path(Bt* bt, const char* path);
void bt_keys_storage_set_default_path(Bt* bt);
FuriHalBleProfileBase* bt_profile_start(Bt* bt, const FuriHalBleProfileTemplate* t, FuriHalBleProfileParams params);
bool bt_profile_restore_default(Bt* bt);
void bt_set_status_changed_callback(Bt* bt, BtStatusChangedCallback cb, void* context);
