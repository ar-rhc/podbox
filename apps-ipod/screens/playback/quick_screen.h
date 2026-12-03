/***************************************************************************
 * Original code from RockBox
 * was: apps/gui/quickscreen.h
 * Copyright (C) 2005 by Kevin Ferrare
 * GNU General Public License (version 2+)
 *
 * Interface to quickscreen.c.
 ****************************************************************************/
#include "button.h"
#include "config.h"


#ifndef _QUICK_SCREEN_H_
#define _QUICK_SCREEN_H_

#include "draw/screen_access.h"

struct settings_list;

enum quickscreen_item {
    QUICKSCREEN_TOP = 0,
    QUICKSCREEN_LEFT,
    QUICKSCREEN_RIGHT,
    QUICKSCREEN_BOTTOM,
    QUICKSCREEN_ITEM_COUNT,
};

/* The boxes on screen are one page of the settings kept: page n holds slots
 * n * QUICKSCREEN_ITEM_COUNT onwards, in the same top/left/right/bottom order. */
#define QUICKSCREEN_PAGES 2
#define QUICKSCREEN_SLOTS (QUICKSCREEN_ITEM_COUNT * QUICKSCREEN_PAGES)

/* What the wheel and Left/Right are doing: normal (volume; Left/Right turn the
 * page), grid (the wheel picks a box, Left/Right change it) or moving a box. */
enum quickscreen_ui_mode {
    QS_MODE_NORMAL = 0,
    QS_MODE_GRID,
    QS_MODE_MOVE,
};

enum quickscreen_return {
    QUICKSCREEN_OK = 0,
    QUICKSCREEN_IN_USB = 0x1,
    QUICKSCREEN_GOTO_SHORTCUTS_MENU = 0x2,
    QUICKSCREEN_CHANGED = 0x4,
    QUICKSCREEN_GOTO_WPS = 0x8,    /* Play: straight to Now Playing */
};

extern int quick_screen_quick(int button_enter);
/* The setting in a box of the page on screen, NULL for an empty one. */
const struct settings_list *quickscreen_visible_item(int slot);
int quickscreen_mode(void);
int quickscreen_page(void);
int quickscreen_highlight(void);   /* the picked box as a quickscreen_item */
bool is_setting_quickscreenable(const struct settings_list *setting);

#endif /*_GUI_QUICK_SCREEN_H_*/
