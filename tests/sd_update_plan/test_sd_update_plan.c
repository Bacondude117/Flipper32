/* Host test for the SD sync file plan (applications/main/wlan_app/sd_update_url.h). */
#include <assert.h>
#include <stdio.h>
#include "sd_update_url.h"

#define A "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
#define B "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"

int main(void) {
    /* Saved manifest present: decided in memory, no SD access. */
    assert(sd_update_plan(true, A, A) == SdPlanSkip);
    assert(sd_update_plan(true, A, B) == SdPlanFetch);
    assert(sd_update_plan(true, NULL, B) == SdPlanFetch); /* new file */
    puts("PASS: with a saved manifest only changed or new files are fetched");

    /* No saved manifest: the caller checks the file size on the card. */
    assert(sd_update_plan(false, NULL, A) == SdPlanCheckSize);
    puts("PASS: without a saved manifest files are checked by size");
    return 0;
}
