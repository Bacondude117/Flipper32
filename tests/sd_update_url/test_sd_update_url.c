/* Host test for the SD sync URL builder (applications/main/wlan_app/sd_update_url.h). */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "sd_update_url.h"

static void expect(const char* rel, const char* want) {
    char out[128];
    assert(sd_update_build_url(out, sizeof(out), "https://h/x", rel));
    if(strcmp(out, want)) {
        printf("FAIL: %s -> %s (want %s)\n", rel, out, want);
        assert(0);
    }
}

int main(void) {
    expect("apps/foo.fap", "https://h/x/apps/foo.fap");
    expect("asset_packs/Kuro - DOS Viruses/Anims/frame_0.bm",
           "https://h/x/asset_packs/Kuro%20-%20DOS%20Viruses/Anims/frame_0.bm");
    expect("infrared/assets/TVs/LG (OLED)#2.ir", "https://h/x/infrared/assets/TVs/LG%20%28OLED%29%232.ir");
    expect("a/b~c_d-e.f", "https://h/x/a/b~c_d-e.f");
    expect("\xc3\xa4.txt", "https://h/x/%C3%A4.txt"); /* UTF-8 bytes */
    puts("PASS: paths are percent-encoded, slashes kept");

    char small[24];
    assert(!sd_update_build_url(small, sizeof(small), "https://h/x", "a b c d e f"));
    assert(sd_update_build_url(small, sizeof(small), "https://h/x", "abc"));
    assert(!strcmp(small, "https://h/x/abc"));
    puts("PASS: refuses instead of truncating");
    return 0;
}
