#pragma once

#include <stdbool.h>
#include <stdint.h>

/* Counts apps that need the BLE radio. Wi-Fi is paused by the first claim and
 * resumed by the last release, and only if it was the claim that paused it. */
typedef struct {
    uint8_t claims;
    bool wifi_paused;
} BtRadioClaimState;

/* True when this is the first claim: the caller should free the radio. */
static inline bool bt_radio_claim_take(BtRadioClaimState* s) {
    if(s->claims == UINT8_MAX) return false;
    return s->claims++ == 0;
}

/* True when the last claim is gone and Wi-Fi should be turned back on. */
static inline bool bt_radio_claim_give(BtRadioClaimState* s) {
    if(s->claims == 0 || --s->claims > 0) return false;
    const bool resume = s->wifi_paused;
    s->wifi_paused = false;
    return resume;
}
