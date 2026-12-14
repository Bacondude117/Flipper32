/* Host tests for main-menu navigation helpers (components/gui/modules/menu_nav.h). */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "menu_nav.h"

static void test_v1_style_migration(void) {
    /* 2.0.0 stored List=0, Dsi=1, Wii=2 under settings version 1. */
    assert(menu_nav_style_from_v1(0) == MENU_NAV_STYLE_LIST);
    assert(menu_nav_style_from_v1(1) == MENU_NAV_STYLE_DSI);
    assert(menu_nav_style_from_v1(2) == MENU_NAV_STYLE_WII);
    /* 3..8 only exist in the newer enum, so they already mean the new styles. */
    for(int v = 3; v < MENU_NAV_STYLE_COUNT; v++) assert(menu_nav_style_from_v1(v) == v);
    assert(menu_nav_style_from_v1(-1) < 0);
    assert(menu_nav_style_from_v1(MENU_NAV_STYLE_COUNT) < 0);
    puts("PASS: v1 menu style values map to the current enum");
}

static void test_wii_wheel_reaches_every_item(void) {
    for(size_t count = 1; count <= 9; count++) {
        unsigned char seen[16] = {0};
        size_t pos = 0;
        seen[pos] = 1;
        for(size_t i = 0; i < count; i++) {
            pos = menu_nav_wii_vertical(pos, count, false, true);
            assert(pos < count);
            seen[pos] = 1;
        }
        assert(pos == 0); /* wraps back to the start after a full turn */
        for(size_t i = 0; i < count; i++) assert(seen[i]);
        /* turning back steps one item at a time and wraps */
        assert(menu_nav_wii_vertical(0, count, true, true) == count - 1);
    }
    puts("PASS: Wii on a single-axis wheel steps through every item");
}

static void test_wii_dpad_keeps_row_toggle(void) {
    /* D-pad boards keep the original 2-row behaviour: up/down switch rows. */
    assert(menu_nav_wii_vertical(0, 7, false, false) == 1);
    assert(menu_nav_wii_vertical(1, 7, false, false) == 0);
    assert(menu_nav_wii_vertical(4, 7, true, false) == 5);
    assert(menu_nav_wii_vertical(6, 7, true, false) == 5); /* lone last item */
    puts("PASS: Wii on a D-pad keeps the row toggle");
}

int main(void) {
    test_v1_style_migration();
    test_wii_wheel_reaches_every_item();
    test_wii_dpad_keeps_row_toggle();
    puts("PASS: menu navigation");
    return 0;
}
