/* Claim counting behind bt_radio_claim()/bt_radio_release() (btshim.c). */
#include "bt_radio_claim.h"

#include <assert.h>
#include <stdio.h>

/* Mirrors btshim.c: pause Wi-Fi on the first claim, resume on the last release. */
static int pauses, resumes;
static bool wifi_on;
static BtRadioClaimState st;

static void claim(void) {
    if(bt_radio_claim_take(&st)) {
        st.wifi_paused = wifi_on;
        if(wifi_on) {
            wifi_on = false;
            pauses++;
        }
    }
}

static void release(void) {
    if(bt_radio_claim_give(&st)) {
        wifi_on = true;
        resumes++;
    }
}

static void reset(bool wifi) {
    st = (BtRadioClaimState){0};
    pauses = resumes = 0;
    wifi_on = wifi;
}

int main(void) {
    /* Wi-Fi on: paused once, resumed once, after the last of two nested claims. */
    reset(true);
    claim();
    claim();
    assert(pauses == 1 && !wifi_on);
    release();
    assert(resumes == 0 && !wifi_on);
    release();
    assert(resumes == 1 && wifi_on);

    /* Wi-Fi off: never touched. */
    reset(false);
    claim();
    release();
    assert(pauses == 0 && resumes == 0 && !wifi_on);

    /* Extra release does nothing. */
    reset(true);
    release();
    assert(resumes == 0 && st.claims == 0);

    /* A later claim cycle pauses again. */
    reset(true);
    claim();
    release();
    claim();
    release();
    assert(pauses == 2 && resumes == 2 && wifi_on);

    /* Saturates instead of wrapping. */
    reset(false);
    for(int i = 0; i < 300; i++) claim();
    assert(st.claims == UINT8_MAX);

    puts("bt_radio_claim: ok");
    return 0;
}
