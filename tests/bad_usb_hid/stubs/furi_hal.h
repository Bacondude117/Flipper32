#pragma once
#include <furi.h>

#define FURI_HAL_BT_ADV_NAME_LENGTH 18
#define GAP_MAC_ADDR_SIZE           6
#define HID_VID_DEFAULT             0x046D
#define HID_PID_DEFAULT             0xC529

typedef enum {
    GapPairingNone,
    GapPairingPinCodeShow,
    GapPairingPinCodeVerifyYesNo,
    GapPairingCount,
} GapPairing;

typedef struct FuriHalUsbInterface FuriHalUsbInterface;
extern FuriHalUsbInterface usb_hid;

typedef struct {
    uint32_t vid;
    uint32_t pid;
    char manuf[32];
    char product[32];
} FuriHalUsbHidConfig;

typedef void (*HidStateCallback)(bool state, void* context);

bool furi_hal_usb_lease_acquire(const char* owner, FuriHalUsbInterface** previous);
bool furi_hal_usb_lease_release(const char* owner, FuriHalUsbInterface* previous);
bool furi_hal_usb_set_config_for_owner(const char* owner, FuriHalUsbInterface* iface, void* ctx);
bool furi_hal_usb_hid_release_for_owner(const char* owner);

void furi_hal_hid_set_state_callback(HidStateCallback cb, void* ctx);
bool furi_hal_hid_is_connected(void);
bool furi_hal_hid_kb_press(uint16_t button);
bool furi_hal_hid_kb_release(uint16_t button);
bool furi_hal_hid_kb_release_all(void);
bool furi_hal_hid_mouse_press(uint8_t button);
bool furi_hal_hid_mouse_release(uint8_t button);
bool furi_hal_hid_mouse_scroll(int8_t delta);
bool furi_hal_hid_mouse_move(int8_t dx, int8_t dy);
bool furi_hal_hid_consumer_key_press(uint16_t button);
bool furi_hal_hid_consumer_key_release(uint16_t button);
bool furi_hal_hid_consumer_key_release_all(void);
uint8_t furi_hal_hid_get_led_state(void);

const char* furi_hal_version_get_name_ptr(void);
bool furi_hal_bt_start_advertising(void);
