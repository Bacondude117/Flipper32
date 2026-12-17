#pragma once
#include <furi_hal.h>
void ble_hid_get_default_mac(uint8_t mac[GAP_MAC_ADDR_SIZE]);
bool ble_hid_remove_pairing(void);
