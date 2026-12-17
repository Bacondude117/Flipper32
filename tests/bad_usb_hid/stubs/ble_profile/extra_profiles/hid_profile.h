#pragma once
#include <furi_hal.h>
#include <furi_ble/profile_interface.h>
bool ble_profile_hid_kb_press(FuriHalBleProfileBase* p, uint16_t button);
bool ble_profile_hid_kb_release(FuriHalBleProfileBase* p, uint16_t button);
bool ble_profile_hid_kb_release_all(FuriHalBleProfileBase* p);
bool ble_profile_hid_mouse_press(FuriHalBleProfileBase* p, uint8_t button);
bool ble_profile_hid_mouse_release(FuriHalBleProfileBase* p, uint8_t button);
bool ble_profile_hid_mouse_release_all(FuriHalBleProfileBase* p);
bool ble_profile_hid_mouse_scroll(FuriHalBleProfileBase* p, int8_t delta);
bool ble_profile_hid_mouse_move(FuriHalBleProfileBase* p, int8_t dx, int8_t dy);
bool ble_profile_hid_consumer_key_press(FuriHalBleProfileBase* p, uint16_t button);
bool ble_profile_hid_consumer_key_release(FuriHalBleProfileBase* p, uint16_t button);
bool ble_profile_hid_consumer_key_release_all(FuriHalBleProfileBase* p);
uint8_t ble_profile_hid_get_led_state(FuriHalBleProfileBase* p);
