/*
 * Amusant v2 (Jellii Unleashed): the Tools page of the upstream menu
 * (CONFIG_AMUSANT_TOOLS; seam 0004 in components/muse/muse_menu.c).
 *
 * Called on the menu's (LVGL) task only. No LVGL here: the menu draws the
 * returned text with its own title, page and hint labels. Keys use the
 * values of muse_menu_key_t (AMUSANT_TOOLS_KEY_*; the seam asserts this).
 * Results of the IR worker and the store task are posted to a small mailbox
 * and taken on the next call, so no other task touches the screen state.
 */
#pragma once

#include <stdbool.h>

#include "amusant_tools.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Opening the Tools page from the menu. false: no memory (the menu stays on its list). */
bool amusant_tools_menu_open(void);

/* A menu key while the page shows. false: the owner chose Exit (closed). */
bool amusant_tools_menu_key(int key);

/* The page's text, after taking any posted result (each menu refresh). */
void amusant_tools_menu_text(amusant_tools_text_t *out);

/* An operation is in flight: the menu's idle close waits for its result. */
bool amusant_tools_menu_busy(void);

/* The menu closes or leaves the page (Exit, idle, screen off, call, video). */
void amusant_tools_menu_close(void);

#ifdef __cplusplus
}
#endif
