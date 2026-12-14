/**
 * @file menu_nav.h
 * Small, dependency-free helpers for main-menu navigation, kept separate from
 * menu.c so they can be tested on the host.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>

/* Must match the MenuStyle enum in menu.h (checked with static asserts in menu.c). */
#define MENU_NAV_STYLE_LIST  0
#define MENU_NAV_STYLE_WII   1
#define MENU_NAV_STYLE_DSI   2
#define MENU_NAV_STYLE_COUNT 9

/**
 * Convert a style saved with settings version 1 to the current enum.
 *
 * Firmware 2.0.0 had List=0, Dsi=1, Wii=2. The Momentum styles reordered the
 * enum (Wii=1, Dsi=2) without bumping the settings version, so a saved Dsi
 * came back as Wii and vice versa. Values 3 and up only exist in the new enum.
 *
 * @return the current style value, or -1 if the value is not a valid style.
 */
static inline int menu_nav_style_from_v1(int v1) {
    if(v1 < 0 || v1 >= MENU_NAV_STYLE_COUNT) return -1;
    if(v1 == 1) return MENU_NAV_STYLE_DSI;
    if(v1 == 2) return MENU_NAV_STYLE_WII;
    return v1;
}

/**
 * Next position for an Up/Down press in the Wii grid (two rows, items laid out
 * column by column).
 *
 * On a D-pad, Up/Down switch rows within the current column. A single-axis
 * wheel only produces Up/Down, so there it steps through the items one by one
 * instead; otherwise a turn would only ever toggle between two items.
 *
 * @param up          true for Up (previous), false for Down (next)
 * @param single_axis true on boards whose only navigation is a rotary wheel
 */
static inline size_t
    menu_nav_wii_vertical(size_t position, size_t count, bool up, bool single_axis) {
    if(count == 0) return 0;
    if(single_axis) {
        if(up) return position > 0 ? position - 1 : count - 1;
        return position + 1 < count ? position + 1 : 0;
    }
    if(position % 2 || (position == count - 1 && count % 2)) return position - 1;
    return position + 1;
}
