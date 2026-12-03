/***************************************************************************
 * Original code from RockBox
 * was: apps/gui/quickscreen.c
 * Copyright (C) 2008 by Jonathan Gordon
 * GNU General Public License (version 2+)
 *
 * The quick screen: four settings bound to the directional buttons, edited
 * in place without leaving playback.
 ****************************************************************************/

#include <stdio.h>
#include "config.h"
#include "system.h"
#include "draw/icon_bitmaps.h"
#include "font.h"
#include "kernel.h"
#include "system/activity.h"
#include "system/shutdown.h"
#include "system/volume.h"
#include "sound.h"
#include "input/action.h"
#include "button.h"
#include "settings/settings_list.h"
#include "lang.h"
#include "playlist/playlist.h"
#include "draw/viewport.h"
#include "audio.h"
#include "quick_screen.h"
#include "speech/talk.h"
#include "widgets/list.h"
#include "widgets/option_select.h"
#include "debug.h"
#include "screens/shortcuts.h"
#include "system/appevents.h"
#include "skin/statusbar_skinned.h"  /* sb_skin_force_next_update */
#include "skin/skin_display.h"        /* skin_mark_dirty */

 /* 2 lines for each of the three vertical sections (top/middle/bottom).
  * With less space than that, the top and bottom each lose a line -- at
  * exactly 5 they would otherwise overlap the middle one. */
#define MIN_LINES (3*2)
#define MAX_NEEDED_LINES 10
 /* pixels between the 2 center items minimum or between text and icons,
  * and between text and parent boundaries */
#define MARGIN 10
#define CENTER_ICONAREA_SIZE (MARGIN+8*2)

/* The viewports live here rather than on gui_syncquickscreen_run's stack so
 * that the redraw callback can paint from them directly. Trap: a redraw
 * deferred to the main loop shows a stale frame until the next pass, visible
 * as a flicker. */
struct gui_quickscreen
{
    const struct settings_list *items[QUICKSCREEN_ITEM_COUNT];
    struct viewport parent[NB_SCREENS];
    struct viewport vps[NB_SCREENS][QUICKSCREEN_ITEM_COUNT];
    struct viewport vp_icons[NB_SCREENS];
    int button_enter;
    int result;
    int volume_item;     /* slot showing Volume, or QUICKSCREEN_ITEM_COUNT */
};

/* The layout below never gives a viewport a negative width or height, nor
 * places one outside the UI viewport: a theme may shrink that to a few pixels
 * to hide this screen, and clearing an out-of-bounds viewport can crash. The
 * icons viewport is the exception, and gui_quickscreen_draw() skips it when
 * it is too small to hold an arrow. */

/* The icons fill the centre, between the four text viewports. */
static void quickscreen_setup_icons(struct viewport *vp_icons,
                                    struct viewport *vps)
{
    vp_icons->x = vps[QUICKSCREEN_LEFT].x + vps[QUICKSCREEN_LEFT].width;
    vp_icons->y = vps[QUICKSCREEN_TOP].y + vps[QUICKSCREEN_TOP].height;

    vp_icons->width = vps[QUICKSCREEN_RIGHT].x - vp_icons->x;
    vp_icons->height = vps[QUICKSCREEN_BOTTOM].y - vp_icons->y;

    /* shrink the icons vp by a few pixels if there is room so the arrows
       aren't drawn right next to the text */
    if (vp_icons->width > CENTER_ICONAREA_SIZE*2)
    {
        vp_icons->x += CENTER_ICONAREA_SIZE*2/6;
        vp_icons->width -= CENTER_ICONAREA_SIZE*2/3;
    }
    if (vp_icons->height > CENTER_ICONAREA_SIZE*2)
    {
        vp_icons->y += CENTER_ICONAREA_SIZE*2/6;
        vp_icons->height -= CENTER_ICONAREA_SIZE*2/3;
    }
}

/* y and height of the four text viewports, each a copy of the parent. */
static void quickscreen_set_y_axis(struct viewport *left,
                                   struct viewport *right,
                                   struct viewport *top,
                                   struct viewport *bottom)
{
    int parent_height = top->height;
    /* nb_lines counts fully visible lines only, so a tiny UI viewport or a
       large font reads as 0 */
    int nb_lines = viewport_get_nb_lines(top) ?: 1;
    int line_height = parent_height/nb_lines;

    /* top and bottom use 2 lines each, if there is room */
    top->height = line_height;
    if (nb_lines >= MIN_LINES)
        top->height *= 2;
    bottom->height = top->height;
    bottom->y += parent_height - bottom->height;

    /* enough space vertically, so put a nice margin */
    if (nb_lines >= MAX_NEEDED_LINES)
    {
        top->y += MARGIN;
        bottom->y -= MARGIN;
    }

    /* left and right take 2 lines, centred; with one line they keep the
       parent's whole height */
    if (nb_lines >= 2)
    {
        left->height = right->height = 2*line_height;
        right->y += parent_height/2 - line_height;
        left->y = right->y;
    }
}

/* x and width of the left and right text viewports, each a copy of the
 * parent; width is what the longer of their two names needs. */
static void quickscreen_set_x_axis(struct viewport *left,
                                   struct viewport *right, int width)
{
    int parent_width = left->width;
    int remaining_width = parent_width - width*2 - CENTER_ICONAREA_SIZE;

    if (remaining_width < 0)
    {
        /* crop the text viewports, keeping room for the icons if it is
           there, or for a margin if not */
        width = parent_width;
        if (width > CENTER_ICONAREA_SIZE)
            width -= CENTER_ICONAREA_SIZE;
        else if (width > MARGIN)
            width -= MARGIN;

        if (width >= 2)
            width /= 2;
    }
    else if (remaining_width > MARGIN*4)
    {
        left->x += MARGIN;
        right->x -= MARGIN;
    }

    right->x += parent_width - width;
    right->width = left->width = width;
}

static void quickscreen_setup_viewports(struct gui_quickscreen *qs,
                                        enum screen_type screen)
{
    struct viewport *parent = &qs->parent[screen];
    struct viewport *vps = qs->vps[screen];
    int width = 0;

    qs->vp_icons[screen] = *parent;
    for (int i = 0; i < QUICKSCREEN_ITEM_COUNT; i++)
    {
        vps[i] = *parent;
        vps[i].flags &= ~VP_FLAG_ALIGNMENT_MASK; /* left-aligned */

        if (qs->items[i] && (i == QUICKSCREEN_LEFT || i == QUICKSCREEN_RIGHT))
        {
            const char *s = P2STR(ID2P(qs->items[i]->lang_id));
            width = MAX(width, font_getstringsize(s, NULL, NULL, parent->font));
        }
    }
    vps[QUICKSCREEN_RIGHT].flags  |= VP_FLAG_ALIGN_RIGHT;
    vps[QUICKSCREEN_TOP].flags    |= VP_FLAG_ALIGN_CENTER;
    vps[QUICKSCREEN_BOTTOM].flags |= VP_FLAG_ALIGN_CENTER;

    /* top and bottom keep the parent's whole width */
    quickscreen_set_x_axis(&vps[QUICKSCREEN_LEFT], &vps[QUICKSCREEN_RIGHT],
                           width);
    quickscreen_set_y_axis(&vps[QUICKSCREEN_LEFT], &vps[QUICKSCREEN_RIGHT],
                           &vps[QUICKSCREEN_TOP], &vps[QUICKSCREEN_BOTTOM]);
    quickscreen_setup_icons(&qs->vp_icons[screen], vps);
}

/* Draw one item into the viewport the caller has already set. */
static void quickscreen_draw_item(struct gui_quickscreen *qs,
                                  struct screen *display,
                                  enum quickscreen_item i, bool single_line)
{
    char buf[MAX_PATH];
    unsigned const char *title, *value;
    int temp;

    title = P2STR(ID2P(qs->items[i]->lang_id));
    temp = option_value_as_int(qs->items[i]);
    value = option_get_valuestring(qs->items[i], buf, MAX_PATH, temp);

    if (single_line)
    {
        char text[MAX_PATH];
        snprintf(text, MAX_PATH, "%s: %s", title, value);
        display->puts_scroll(0, 0, text);
    }
    else
    {
        display->puts_scroll(0, 0, title);
        display->puts_scroll(0, 1, value);
    }
}

/* Repaint just the viewports showing the setting that moved. The icons and the
 * other three items are unchanged, and on this hardware a whole-screen clear
 * for a one-line change is visible. Matched by setting rather than by index,
 * so a setting occupying two slots updates in both. */
static void quickscreen_update(struct gui_quickscreen *qs,
                               enum quickscreen_item selected)
{
    FOR_NB_SCREENS(screen)
    {
        struct screen *display = &screens[screen];
        struct viewport *vps = qs->vps[screen];

        /* Same stand-down as the full draw: the skin owns the screen. */
        if (sb_skin_draws_quickscreen(screen))
        {
            sb_skin_force_next_update();
            skin_mark_dirty(screen);
            continue;
        }

        for (int i = 0; i < QUICKSCREEN_ITEM_COUNT; i++)
        {
            if (qs->items[i] != qs->items[selected])
                continue;

            struct viewport *last_vp = display->set_viewport(&vps[i]);
            display->clear_viewport();
            quickscreen_draw_item(qs, display, i,
                                  viewport_get_nb_lines(&vps[i]) < 2);
            display->set_viewport(last_vp);
        }

        skin_mark_dirty(screen);
    }
}

static void gui_quickscreen_draw(struct gui_quickscreen *qs,
                                 enum screen_type screen)
{
    int i;
    struct screen *display = &screens[screen];
    struct viewport *parent = &qs->parent[screen];
    struct viewport *vps = qs->vps[screen];
    struct viewport *vp_icons = &qs->vp_icons[screen];
    struct viewport *last_vp;

    /* A base skin carrying the quickscreen tags draws this screen itself, and
     * this layout would land on top of it as a second, unstyled copy. Stand
     * down, but still say the values moved -- nothing else tells the skin. */
    if (sb_skin_draws_quickscreen(screen))
    {
        sb_skin_force_next_update();
        skin_mark_dirty(screen);
        return;
    }

    last_vp = display->set_viewport(parent);
    display->clear_viewport();

    for (i = 0; i < QUICKSCREEN_ITEM_COUNT; i++)
    {
        struct viewport *vp = &vps[i];
        if (!qs->items[i])
            continue;
        display->set_viewport(vp);
        quickscreen_draw_item(qs, display, i, viewport_get_nb_lines(vp) < 2);
    }
    /* draw the icons, if an arrow fits */
    if (parent->width > CENTER_ICONAREA_SIZE && vp_icons->height >= 8)
    {
        display->set_viewport(vp_icons);

        if (qs->items[QUICKSCREEN_TOP] != NULL)
        {
            display->mono_bitmap(bitmap_icons_7x8[Icon_UpArrow],
                (vp_icons->width/2) - 3, 0, 7, 8);
        }
        if (qs->items[QUICKSCREEN_RIGHT] != NULL)
        {
            display->mono_bitmap(bitmap_icons_7x8[Icon_FastForward],
                vp_icons->width - 7, (vp_icons->height/2) - 4, 7, 8);
        }
        if (qs->items[QUICKSCREEN_LEFT] != NULL)
        {
            display->mono_bitmap(bitmap_icons_7x8[Icon_FastBackward],
                0, (vp_icons->height/2) - 4, 7, 8);
        }
        if (qs->items[QUICKSCREEN_BOTTOM] != NULL)
        {
            display->mono_bitmap(bitmap_icons_7x8[Icon_DownArrow],
                (vp_icons->width/2) - 3, vp_icons->height - 8, 7, 8);
        }
    }

    display->set_viewport(parent);
    skin_mark_dirty(screen);
    display->set_viewport(last_vp);
}

static void quickscreen_draw_cb(unsigned short id, void *data, void *userdata);

/* Take the screen down: stop scrolling, drop the theme viewport, pop the
 * activity. Shared by the normal exit and the USB one, which has to run it
 * before the USB screen draws over us. */
static void quickscreen_cleanup(void *param)
{
    struct gui_quickscreen *qs = (struct gui_quickscreen *)param;

    remove_event_ex(GUI_EVENT_NEED_UI_UPDATE, quickscreen_draw_cb, qs);

    FOR_NB_SCREENS(i)
    {
        for (int j = 0; j < QUICKSCREEN_ITEM_COUNT; j++)
            screens[i].scroll_stop_viewport(&qs->vps[i][j]);
        viewportmanager_theme_undo(i, true);
    }

    pop_current_activity();
}

static void quickscreen_draw_cb(unsigned short id, void *data, void *userdata)
{
    (void)id;
    (void)data;

    FOR_NB_SCREENS(i)
        gui_quickscreen_draw((struct gui_quickscreen *)userdata, i);
}

static void talk_qs_option(const struct settings_list *opt, bool enqueue)
{
    if (!global_settings.talk_menu || !opt)
        return;

    if (enqueue)
        talk_id(opt->lang_id, enqueue);
    option_talk_value(opt, option_value_as_int(opt), enqueue);
}

/* What is on screen: one page of QUICKSCREEN_ITEM_COUNT boxes out of
 * QUICKSCREEN_SLOTS kept. The skin tokens read these through the functions
 * below, so they live here and not in struct gui_quickscreen. */
static int qs_mode, qs_page, qs_nav;     /* qs_nav: 0 to QUICKSCREEN_SLOTS - 1 */
static long qs_idle_end, qs_entered;
static int qs_held;                      /* a button taken once, ignored till let go */
static const struct settings_list *qs_undo[QUICKSCREEN_SLOTS];

/* The order the wheel walks a page: the grid read left to right, top down */
static const int8_t qs_nav_slot[QUICKSCREEN_ITEM_COUNT] = {
    QUICKSCREEN_LEFT, QUICKSCREEN_TOP, QUICKSCREEN_RIGHT, QUICKSCREEN_BOTTOM };

#define QS_GRID_IDLE (5 * HZ)    /* grid mode gives the wheel back to volume */
#define QS_ENTRY_GRACE (HZ * 3 / 4)  /* a held entry button is not a Leave */

const struct settings_list *quickscreen_visible_item(int slot)
{
    return global_settings.qs_items[qs_page * QUICKSCREEN_ITEM_COUNT + slot];
}

int quickscreen_mode(void)
{
    return qs_mode;
}

int quickscreen_page(void)
{
    return qs_page;
}

int quickscreen_highlight(void)
{
    return qs_nav_slot[qs_nav % QUICKSCREEN_ITEM_COUNT];
}

static int qs_flat(int nav)
{
    return nav / QUICKSCREEN_ITEM_COUNT * QUICKSCREEN_ITEM_COUNT
           + qs_nav_slot[nav % QUICKSCREEN_ITEM_COUNT];
}

/* Point the boxes at the page on screen. */
static void qs_load_items(struct gui_quickscreen *qs)
{
    qs->volume_item = QUICKSCREEN_ITEM_COUNT;
    for (int i = 0; i < QUICKSCREEN_ITEM_COUNT; i++)
    {
        const struct settings_list *s = quickscreen_visible_item(i);

        if (!is_setting_quickscreenable(s))
            s = NULL;
        qs->items[i] = s;
        if (s && s->lang_id == LANG_VOLUME)
            qs->volume_item = i;
    }
}

/* One Left or Right step on a box. A box with a range stops at its ends and
 * speeds up while the button is held; any other changes once per press. */
static bool qs_adjust(struct gui_quickscreen *qs, int item, bool previous)
{
    static long last;
    static int streak;
    const struct settings_list *s = qs->items[item];
    bool ranged;
    int steps = 1;

    if (!s)
        return false;
    ranged = (s->flags & F_T_MASK) == F_T_INT && !(s->flags & F_CHOICE_SETTING);
    streak = TIME_BEFORE(current_tick, last + HZ / 3) ? streak + 1 : 1;
    last = current_tick;
    if (!ranged && streak > 1)
        return false;
    if (ranged)
        steps = MIN(1 + streak / 8, 10);

    for (; steps > 0; steps--)
    {
        int before = option_value_as_int(s);

        option_select_next_val(s, previous, true);
        if (ranged && (previous ? option_value_as_int(s) > before
                                : option_value_as_int(s) < before))
        {
            option_select_next_val(s, !previous, true);   /* it wrapped */
            break;
        }
    }
    talk_qs_option(s, false);
    return true;
}

static void qs_set_nav(struct gui_quickscreen *qs, int nav)
{
    qs_nav = nav;
    qs_page = nav / QUICKSCREEN_ITEM_COUNT;
    qs_load_items(qs);
}

/*
 * What the buttons do in each mode. Normal: Left and Right turn the page,
 * Select enters grid mode, Menu leaves; the wheel is volume, and held Select
 * opens Shortcuts (the caller's). Grid: the wheel picks a box, Left and Right
 * change it, Select or Menu go back, held Select starts moving the box. In
 * both, Play leaves for Now Playing. Moving: the wheel carries the box through the slots, Select drops it,
 * Menu puts the order back.
 *  - changed : set to the box that changed, or left alone
 *  - redraw : set when the page, mode or picked box changed
 * returns : true when the button was taken here
 */
static bool qs_handle(struct gui_quickscreen *qs, int button, bool *leave,
                      int *changed, bool *redraw)
{
    bool wheel = button == ACTION_QS_VOLUP || button == ACTION_QS_VOLDOWN;
    int step = button == ACTION_QS_VOLUP ? 1 : QUICKSCREEN_SLOTS - 1;
    int physical = button == ACTION_QS_DOWN ? BUTTON_PLAY
                 : button == ACTION_QS_TOP ? BUTTON_MENU
                 : button == ACTION_QS_LEFT ? BUTTON_LEFT
                 : button == ACTION_QS_RIGHT ? BUTTON_RIGHT : 0;

    /* A button that changed the mode or the page repeats while it is held:
     * ignore the repeats, or the mode would flip back at once. */
    if (physical && physical == qs_held)
        return true;

    if (button == ACTION_QS_DOWN && qs_mode != QS_MODE_MOVE)
    {
        qs->result |= QUICKSCREEN_GOTO_WPS;
        *leave = true;
        return true;
    }

    switch (qs_mode)
    {
        case QS_MODE_NORMAL:
            if (button == ACTION_QS_LEFT || button == ACTION_QS_RIGHT)
            {
                qs_page = (qs_page + (button == ACTION_QS_RIGHT ? 1
                           : QUICKSCREEN_PAGES - 1)) % QUICKSCREEN_PAGES;
                qs_held = physical;
                qs_load_items(qs);
                *redraw = true;
                return true;
            }
            if (button == ACTION_STD_CANCEL)
            {
                /* Select enters grid mode on release, so a tap that opened
                 * this screen must not count */
                if (TIME_BEFORE(current_tick, qs_entered + QS_ENTRY_GRACE))
                    return true;
                qs_mode = QS_MODE_GRID;
                /* The box last picked on this page, else its first */
                if (qs_nav / QUICKSCREEN_ITEM_COUNT != qs_page)
                    qs_nav = qs_page * QUICKSCREEN_ITEM_COUNT;
                qs_held = physical;
                *redraw = true;
                return true;
            }
            if (button == ACTION_QS_TOP)
            {
                if (TIME_AFTER(current_tick, qs_entered + QS_ENTRY_GRACE))
                    *leave = true;
                return true;
            }
            return false;

        case QS_MODE_GRID:
            if (wheel)
            {
                qs_set_nav(qs, (qs_nav + step) % QUICKSCREEN_SLOTS);
                *redraw = true;
                return true;
            }
            if (button == ACTION_QS_LEFT || button == ACTION_QS_RIGHT)
            {
                int item = qs_nav_slot[qs_nav % QUICKSCREEN_ITEM_COUNT];

                if (qs_adjust(qs, item, button == ACTION_QS_LEFT))
                    *changed = item;
                return true;
            }
            if (button == ACTION_QS_TOP || button == ACTION_STD_CANCEL)
            {
                qs_mode = QS_MODE_NORMAL;
                qs_held = physical;
                *redraw = true;
                return true;
            }
            if (button == ACTION_STD_CONTEXT)
            {
                memcpy(qs_undo, global_settings.qs_items, sizeof(qs_undo));
                qs_mode = QS_MODE_MOVE;
                *redraw = true;
                return true;
            }
            return false;

        case QS_MODE_MOVE:
            if (wheel)
            {
                int to = (qs_nav + step) % QUICKSCREEN_SLOTS;
                const struct settings_list *tmp =
                    global_settings.qs_items[qs_flat(qs_nav)];

                global_settings.qs_items[qs_flat(qs_nav)] =
                    global_settings.qs_items[qs_flat(to)];
                global_settings.qs_items[qs_flat(to)] = tmp;
                qs_set_nav(qs, to);
                qs->result |= QUICKSCREEN_CHANGED;
                *redraw = true;
            }
            else if (button == ACTION_STD_CANCEL)   /* Select: drop it here */
            {
                qs_mode = QS_MODE_GRID;
                *redraw = true;
            }
            else if (button == ACTION_QS_TOP)       /* Menu: put it all back */
            {
                memcpy(global_settings.qs_items, qs_undo, sizeof(qs_undo));
                qs_held = physical;
                qs_mode = QS_MODE_GRID;
                qs_load_items(qs);
                *redraw = true;
            }
            /* every other button is ignored while a box is moving */
            return true;
    }
    return false;
}


static int gui_syncquickscreen_run(struct gui_quickscreen * qs, int button_enter, bool *usb)
{
    int button;
    /* To quit we need either :
     *  - a second press on the button that made us enter
     *  - an action taken while pressing the enter button,
     *    then release the enter button*/
    bool can_quit = false;

    qs->button_enter = button_enter;
    qs->result = QUICKSCREEN_OK;

    push_current_activity(ACTIVITY_QUICKSCREEN);

    FOR_NB_SCREENS(i)
    {
        screens[i].set_viewport(NULL);
        screens[i].scroll_stop();
        viewportmanager_theme_enable(i, true, &qs->parent[i]);
        quickscreen_setup_viewports(qs, i);
        gui_quickscreen_draw(qs, i);
    }
    add_event_ex(GUI_EVENT_NEED_UI_UPDATE, false, quickscreen_draw_cb, qs);
    *usb = false;
    /* Announce current selection on entering this screen. This is all
       queued up, but can be interrupted as soon as a setting is
       changed. */
    cond_talk_ids(VOICE_QUICKSCREEN);
    talk_qs_option(qs->items[QUICKSCREEN_TOP], true);
    if (qs->items[QUICKSCREEN_TOP] != qs->items[QUICKSCREEN_BOTTOM])
        talk_qs_option(qs->items[QUICKSCREEN_BOTTOM], true);
    talk_qs_option(qs->items[QUICKSCREEN_LEFT], true);
    if (qs->items[QUICKSCREEN_LEFT] != qs->items[QUICKSCREEN_RIGHT])
        talk_qs_option(qs->items[QUICKSCREEN_RIGHT], true);

    while (true) {
        int changed = -1;
        bool leave = false, redraw = false, handled = false;

        button = get_action(CONTEXT_QUICKSCREEN, HZ/5);
        /* The USB screen runs inside the handler, so the quickscreen has to
         * take itself down first -- otherwise it is still the current
         * activity, with its theme viewport in place, underneath it. */
        if (default_event_handler_ex(button, quickscreen_cleanup, qs)
            == SYS_USB_CONNECTED)
        {
            *usb = true;
            return qs->result | QUICKSCREEN_IN_USB;
        }
        /* A button taken once stays ignored while it is held, and is let go of
         * on the first idle pass after it is released: its release raises no
         * action of its own, so only here can that be seen. */
        if (button == ACTION_NONE && qs_held && !(button_status() & qs_held))
            qs_held = 0;

        if (button != ACTION_NONE)
            qs_idle_end = current_tick + QS_GRID_IDLE;
        else if (qs_mode == QS_MODE_GRID && TIME_AFTER(current_tick, qs_idle_end))
        {
            qs_mode = QS_MODE_NORMAL;       /* the wheel is volume again */
            redraw = true;
        }

        if (qs_handle(qs, button, &leave, &changed, &redraw))
        {
            if (leave)
                break;
            if (changed >= 0)
            {
                qs->result |= QUICKSCREEN_CHANGED;
                can_quit = true;
                quickscreen_update(qs, changed);
            }
            handled = true;
        }
        else if (button == button_enter)
            can_quit = true;
        else if (button == ACTION_QS_VOLUP || button == ACTION_QS_VOLDOWN)
        {
            adjust_volume(button == ACTION_QS_VOLUP ? 1 : -1);
            talk_settle();
            if (global_settings.talk_menu)
                talk_value_decimal(sound_val2phys(SOUND_VOLUME,
                                                  global_status.volume),
                                   UNIT_DB, sound_numdecimals(SOUND_VOLUME),
                                   false);

            /* The volume keys change a setting this screen may be displaying,
             * and nothing else on this branch redraws it. Only worth the pass
             * when Volume occupies a slot; a skin drawing its own quickscreen
             * returns from the draw and is served by the force below. */
            if (qs->volume_item < QUICKSCREEN_ITEM_COUNT)
                quickscreen_update(qs, qs->volume_item);
        }
        else if (button == ACTION_STD_CONTEXT)
        {
            qs->result |= QUICKSCREEN_GOTO_SHORTCUTS_MENU;
            break;
        }
        if (redraw)
        {
            FOR_NB_SCREENS(i)
                gui_quickscreen_draw(qs, i);
        }

        if (!handled)
        {
            if ((button == button_enter) && can_quit)
                break;

            if (button == ACTION_STD_CANCEL)
                break;
        }

        /* A base skin may show a setting this screen just changed -- shuffle,
         * repeat, a brightness slider. Bypass the status bar's update_delay so
         * it agrees with the row the user is looking at. Only on a real press:
         * get_action() above times out five times a second, and forcing on
         * those would repaint the bar continuously for as long as the
         * quickscreen is open. */
        if (button != ACTION_NONE)
            sb_skin_force_next_update();
    }
    /* Notify that we're exiting this screen */
    cond_talk_ids_fq(VOICE_OK);
    quickscreen_cleanup(qs);

    return qs->result;
}

int quick_screen_quick(int button_enter)
{
    struct gui_quickscreen qs;
    int before[QUICKSCREEN_SLOTS];
    bool usb = false;

    qs_mode = QS_MODE_NORMAL;
    qs_page = 0;
    qs_nav = 0;
    qs_entered = current_tick;
    qs_idle_end = current_tick + QS_GRID_IDLE;
    qs_held = (button_status() & BUTTON_MENU) ? BUTTON_MENU : 0;
    qs_load_items(&qs);

    /* Every box on every page, so a change on the other page is marked too */
    for (int i = 0; i < QUICKSCREEN_SLOTS; ++i)
    {
        const struct settings_list *s = global_settings.qs_items[i];

        before[i] = is_setting_quickscreenable(s) && s
                    ? option_value_as_int(s) : 0;
    }

    int ret = gui_syncquickscreen_run(&qs, button_enter, &usb);
    qs_mode = QS_MODE_NORMAL;
    if (ret & QUICKSCREEN_CHANGED)
    {
        /* As option_screen() does: a theme setting moved here belongs in the
         * theme's overlay, or the next theme load discards it. Once per
         * setting at the end, not per press, since each mark is a write. */
        for (int i = 0; i < QUICKSCREEN_SLOTS; ++i)
        {
            const struct settings_list *s = global_settings.qs_items[i];

            if (s && is_setting_quickscreenable(s)
                && option_value_as_int(s) != before[i])
                settings_mark_user_tweak(s);
        }
        settings_save();
    }
    if (usb)
        return QUICKSCREEN_IN_USB;
    if (ret & QUICKSCREEN_GOTO_WPS)
        return QUICKSCREEN_GOTO_WPS;
    return ret & QUICKSCREEN_GOTO_SHORTCUTS_MENU ? QUICKSCREEN_GOTO_SHORTCUTS_MENU :
                                                   QUICKSCREEN_OK;
}

/* stuff to make the quickscreen configurable */
bool is_setting_quickscreenable(const struct settings_list *setting)
{
    if (!setting)
        return true;

    /* to keep things simple, only settings which have a lang_id set are ok */
    if (setting->lang_id < 0 || (setting->flags & F_BANFROMQS))
        return false;

    switch (setting->flags & F_T_MASK)
    {
        case F_T_BOOL:
            return true;
        case F_T_INT:
        case F_T_UINT:
            return (setting->RESERVED != NULL);
        default:
            return false;
    }
}
