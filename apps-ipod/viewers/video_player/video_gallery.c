/***************************************************************************
 * GNU General Public License (version 2+)
 *
 * Videos as posters: a carousel, and a 2x3 grid. A clip's poster is
 * /Videos/.posters/<name>.bmp, at most 160x120, made on the computer by
 * tools/ipod-poster.sh. A clip without one gets a plain tile.
 ****************************************************************************/
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "config.h"
#include "system.h"
#include "kernel.h"
#include "font.h"
#include "file.h"
#include "dir.h"
#include "lcd.h"
#include "lang.h"
#include "string-extra.h"
#include "input/action.h"
#include "system/shutdown.h"            /* default_event_handler */
#include "widgets/list.h"
#include "widgets/splash.h"
#include "draw/viewport.h"
#include "draw/bmp.h"
#include "draw/icon.h"
#include "root_menu.h"
#include "viewers/video_player/video_player.h"
#include "viewers/video_player/video_gallery.h"

#define VIDEO_DIR   "/Videos"
#define POSTER_DIR  VIDEO_DIR "/.posters"
#define VIEW_FILE   ROCKBOX_DIR "/videos_view"
#define CLIPS_MAX   200
#define POSTER_W    160
#define POSTER_H    120
#define SLOTS       8                   /* > the 6 a grid shows */

enum { VIEW_CAROUSEL, VIEW_GRID, VIEW_FILES, VIEW_COUNT };

static struct { char name[MAX_PATH]; } clips[CLIPS_MAX];
static int clip_ct;

/* The posters decoded lately, least recently drawn replaced first */
static struct
{
    int clip;                           /* -1 empty */
    unsigned stamp;
    int w, h;
    fb_data px[POSTER_W * POSTER_H];
} slots[SLOTS];
static unsigned stamp;
static fb_data scaled[POSTER_W * POSTER_H];

static int by_name(const void *a, const void *b)
{
    return strcasecmp(((const typeof(clips[0]) *)a)->name,
                      ((const typeof(clips[0]) *)b)->name);
}

static void scan(void)
{
    DIR *d = opendir(VIDEO_DIR);
    struct dirent *e;
    clip_ct = 0;
    if (!d)
        return;
    while (clip_ct < CLIPS_MAX && (e = readdir(d)) != NULL) {
        size_t len = strlen(e->d_name);
        if (e->d_name[0] == '.' || len < 5 || len >= sizeof(clips[0].name) ||
            strcasecmp(e->d_name + len - 4, ".mp4"))
            continue;
        strmemccpy(clips[clip_ct++].name, e->d_name, sizeof(clips[0].name));
    }
    closedir(d);
    qsort(clips, clip_ct, sizeof(clips[0]), by_name);
    for (int s = 0; s < SLOTS; s++)
        slots[s].clip = -1;
}

/* ---- posters ------------------------------------------------------------- */

/* A plain tile for a clip with no poster: a colour from its name, and a play
 * triangle. */
static void tile(int s, const char *name)
{
    unsigned h = 0;
    for (const char *p = name; *p; p++)
        h = h * 31 + (unsigned char)*p;
    int r = 30 + (h & 0x3f), g = 30 + ((h >> 6) & 0x3f), b = 50 + ((h >> 12) & 0x5f);
    for (int y = 0; y < POSTER_H; y++)
        for (int x = 0; x < POSTER_W; x++) {
            /* a triangle with its tip right of centre */
            int dx = x - (POSTER_W / 2 - 12), dy = y - POSTER_H / 2;
            bool in = dx >= 0 && dx < 36 && abs(dy) * 36 < (36 - dx) * 22;
            slots[s].px[y * POSTER_W + x] =
                in ? FB_RGBPACK(235, 235, 235) : FB_RGBPACK(r, g, b);
        }
    slots[s].w = POSTER_W;
    slots[s].h = POSTER_H;
}

static int poster_slot(int c)
{
    int s, oldest = 0;
    char path[MAX_PATH], base[MAX_PATH];
    struct bitmap bm;

    for (s = 0; s < SLOTS; s++)
        if (slots[s].clip == c)
            goto hit;
    for (s = 0; s < SLOTS; s++)
        if (slots[s].clip < 0 || slots[s].stamp < slots[oldest].stamp)
            oldest = s;
    s = oldest;
    strmemccpy(base, clips[c].name, sizeof(base));
    base[strlen(base) - 4] = '\0';
    snprintf(path, sizeof(path), POSTER_DIR "/%s.bmp", base);
    bm.data = (unsigned char *)slots[s].px;
    bm.width = bm.height = 0;
    if (read_bmp_file(path, &bm, sizeof(slots[s].px), FORMAT_NATIVE, NULL) > 0
        && bm.width > 0 && bm.width <= POSTER_W
        && bm.height > 0 && bm.height <= POSTER_H) {
        slots[s].w = bm.width;
        slots[s].h = bm.height;
    } else {
        tile(s, base);
    }
    slots[s].clip = c;
hit:
    slots[s].stamp = ++stamp;
    return s;
}

/* Poster c at (x, y) in a w x h box, dimmed to dim/256 */
static void draw_poster(int c, int x, int y, int w, int h, int dim)
{
    const int s = poster_slot(c);
    const fb_data *src = slots[s].px;
    const int sw = slots[s].w, sh = slots[s].h;

    if (w == sw && h == sh && dim == 256) {
        lcd_bitmap(src, x, y, w, h);
        return;
    }
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++) {
            fb_data p = src[(j * sh / h) * sw + i * sw / w];
            scaled[j * w + i] = FB_RGBPACK(RGB_UNPACK_RED(p) * dim >> 8,
                                           RGB_UNPACK_GREEN(p) * dim >> 8,
                                           RGB_UNPACK_BLUE(p) * dim >> 8);
        }
    lcd_bitmap(scaled, x, y, w, h);
}

/* ---- the two views ------------------------------------------------------- */

#define C_BG     LCD_RGBPACK(8, 20, 42)
#define C_FG     LCD_RGBPACK(255, 255, 255)
#define C_DIM    LCD_RGBPACK(150, 170, 190)
#define C_ACCENT LCD_RGBPACK(58, 141, 255)

static void centred(const char *s, int y, unsigned colour)
{
    char t[64];
    int w, h;
    strmemccpy(t, s, sizeof(t));
    char *dot = strrchr(t, '.');
    if (dot)
        *dot = '\0';
    while (lcd_getstringsize(t, &w, &h), w > LCD_WIDTH - 8 && strlen(t) > 4)
        t[strlen(t) - 1] = '\0';
    lcd_set_foreground(colour);
    lcd_putsxy((LCD_WIDTH - w) / 2, y, t);
}

static void draw_carousel(int sel)
{
    char where[24];
    lcd_set_background(C_BG);
    lcd_clear_display();
    if (sel > 0)
        draw_poster(sel - 1, 8, 62, 64, 48, 128);
    if (sel < clip_ct - 1)
        draw_poster(sel + 1, LCD_WIDTH - 72, 62, 64, 48, 128);
    draw_poster(sel, (LCD_WIDTH - POSTER_W) / 2, 34, POSTER_W, POSTER_H, 256);
    lcd_set_foreground(C_ACCENT);
    lcd_drawrect((LCD_WIDTH - POSTER_W) / 2 - 1, 33, POSTER_W + 2, POSTER_H + 2);
    centred(clips[sel].name, 170, C_FG);
    snprintf(where, sizeof(where), "%d of %d", sel + 1, clip_ct);
    centred(where, 192, C_DIM);
    lcd_update();
}

#define GRID_ROWS 3
/* Every x, y and size here is a multiple of 8: the blit to the 6G's screen is
 * only known to cope with bitmaps laid out that way. */
#define CELL_W 88
#define CELL_H 64
#define CELL_X0 40
#define CELL_X1 192
#define CELL_Y0 8
#define CELL_DY 72

static void draw_grid(int sel)
{
    const int first = MAX(0, sel / 2 - 2) * 2;
    lcd_set_background(C_BG);
    lcd_clear_display();
    for (int k = 0; k < GRID_ROWS * 2 && first + k < clip_ct; k++) {
        const int i = first + k;
        const int x = k % 2 ? CELL_X1 : CELL_X0;
        const int y = CELL_Y0 + (k / 2) * CELL_DY;
        draw_poster(i, x, y, CELL_W, CELL_H, i == sel ? 256 : 140);
        if (i == sel) {
            lcd_set_foreground(C_ACCENT);
            lcd_drawrect(x - 2, y - 2, CELL_W + 4, CELL_H + 4);
        }
    }
    centred(clips[sel].name, LCD_HEIGHT - 16, C_FG);
    lcd_update();
}

/* Until backed out of (GO_TO_PREVIOUS) or sent elsewhere */
static int run_view(int view, int sel)
{
    struct viewport vp;
    int ret = GO_TO_PREVIOUS;

    viewportmanager_theme_enable(SCREEN_MAIN, false, &vp);
    lcd_set_viewport(NULL);
    lcd_setfont(FONT_UI);
    for (;;) {
        int a;
        if (view == VIEW_CAROUSEL)
            draw_carousel(sel);
        else
            draw_grid(sel);
        a = get_action(CONTEXT_LIST, TIMEOUT_BLOCK);
        if (a == ACTION_STD_NEXT || a == ACTION_STD_NEXTREPEAT) {
            if (sel < clip_ct - 1)
                sel++;
        } else if (a == ACTION_STD_PREV || a == ACTION_STD_PREVREPEAT) {
            if (sel > 0)
                sel--;
        } else if (a == ACTION_STD_CANCEL) {
            break;
        } else if (a == ACTION_STD_MENU) {
            ret = GO_TO_ROOT;
            break;
        } else if (a == ACTION_STD_OK) {
            char path[MAX_PATH];
            snprintf(path, sizeof(path), VIDEO_DIR "/%s", clips[sel].name);
            ret = video_player(path);
            viewportmanager_theme_enable(SCREEN_MAIN, false, &vp);
            lcd_set_viewport(NULL);
            if (ret != GO_TO_PREVIOUS)
                break;
        } else if (default_event_handler(a) == SYS_USB_CONNECTED) {
            ret = GO_TO_ROOT;
            break;
        }
    }
    viewportmanager_theme_undo(SCREEN_MAIN, true);
    return ret;
}

/* ---- the sub-menu -------------------------------------------------------- */

static const char *view_row(int row, void *data, char *buf, size_t len)
{
    static const char *const names[VIEW_COUNT] =
        { "Carousel", "Grid", "File list" };
    (void)data; (void)buf; (void)len;
    return names[row];
}

/* Icons and row kinds as the Music lists have them: the two poster views open
 * a list of clips like a library container, the file list opens a folder. */
static enum themable_icons view_icon(int row, void *data)
{
    (void)data;
    return row == VIEW_FILES ? Icon_Folder : Icon_Playlist;
}

static enum list_row_kind view_kind(int row, void *data)
{
    (void)data;
    return row == VIEW_FILES ? LIST_ROW_MENU : LIST_ROW_CONTAINER;
}

/* The last view used, so the menu opens on it */
static int view_load(void)
{
    char c = '0';
    int fd = open(VIEW_FILE, O_RDONLY);
    if (fd >= 0) {
        if (read(fd, &c, 1) != 1)
            c = '0';
        close(fd);
    }
    return c >= '0' && c < '0' + VIEW_COUNT ? c - '0' : 0;
}

static void view_save(int view)
{
    char c = '0' + view;
    int fd = open(VIEW_FILE, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd >= 0) {
        write(fd, &c, 1);
        close(fd);
    }
}

int video_gallery_run(void)
{
    struct simplelist_info info;
    int selection = view_load(), ret = GO_TO_PREVIOUS;

    for (;;) {
        simplelist_info_init(&info, "Videos", VIEW_COUNT, NULL);
        info.get_name = view_row;
        info.get_icon = view_icon;
        info.get_kind = view_kind;
        info.selection = selection;
        if (simplelist_show_list(&info))
            return GO_TO_ROOT;
        if (info.selection == -2)
            return GO_TO_WPS;
        if (info.selection < 0)
            return GO_TO_PREVIOUS;
        selection = info.selection;
        view_save(selection);
        if (selection == VIEW_FILES)
            return VIDEO_GALLERY_FILES;
        scan();
        if (!clip_ct) {
            splash(HZ * 2, "No videos in /Videos");
            continue;
        }
        ret = run_view(selection, 0);
        if (ret != GO_TO_PREVIOUS)
            return ret;
    }
}
