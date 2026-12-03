/***************************************************************************
 * GNU General Public License (version 2+)
 *
 * Pomodoro: a focus timer that keeps running after the screen is left: the
 * state below lives for the whole session, and a background tick (and the
 * screen, while open) moves it from period to period. The wheel changes the
 * focus length while it is stopped. Play or Select starts and pauses, held
 * Play opens the Pomodoro settings, Right skips to the next period, Left
 * resets the period, Menu leaves and the timer keeps running. Focus sessions
 * done today are kept in .rockbox/pomodoro.txt as "<yyyymmdd> <count>".
 ****************************************************************************/
#include "config.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "timefuncs.h"
#include "lcd.h"
#include "font.h"
#include "kernel.h"
#include "file.h"
#include "backlight.h"
#include "input/action.h"
#include "settings/settings.h"
#include "audio/beep.h"
#include "system/bg_task.h"
#include "piezo.h"
#include "root_menu.h"
#include "draw/screen_access.h"
#include "draw/viewport.h"
#include "screens/pomodoro.h"

#define COUNT_FILE ROCKBOX_DIR "/pomodoro.txt"
#define DOTS 8

enum { FOCUS, SHORT_BREAK, LONG_BREAK };

static int phase, done_today;
static bool running;
static long end_tick, paused_left;      /* ticks */
static bool started;                    /* state set up by pomodoro_ready() */
static bool in_poll;                    /* a phase change is under way */

static long phase_ticks(void)
{
    int min = phase == FOCUS ? global_settings.pomo_focus
            : phase == SHORT_BREAK ? global_settings.pomo_short
            : global_settings.pomo_long;

    return (long)min * 60 * HZ;
}

static long ticks_left(void)
{
    long t = running ? end_tick - current_tick : paused_left;

    return t < 0 ? 0 : t;
}

/* ---- sessions done today ---- */

static long today(void)
{
    struct tm *t = get_time();

    return (t->tm_year + 1900) * 10000L + (t->tm_mon + 1) * 100 + t->tm_mday;
}

static void count_load(void)
{
    char buf[32] = "";
    int fd = open(COUNT_FILE, O_RDONLY);
    long day = 0;
    int n = 0;

    done_today = 0;
    if (fd >= 0)
    {
        read(fd, buf, sizeof(buf) - 1);
        close(fd);
        if (sscanf(buf, "%ld %d", &day, &n) == 2 && day == today())
            done_today = n;
    }
}

static void count_save(void)
{
    char buf[32];
    int fd = open(COUNT_FILE, O_WRONLY | O_CREAT | O_TRUNC, 0666);

    if (fd < 0)
        return;
    write(fd, buf, snprintf(buf, sizeof(buf), "%ld %d\n", today(), done_today));
    close(fd);
}

/* ---- drawing ---- */

static void text_center(int y, const char *s, unsigned colour)
{
    int w, h;

    lcd_getstringsize(s, &w, &h);
    lcd_set_foreground(colour);
    lcd_putsxy((LCD_WIDTH - w) / 2, y, s);
}

/* Seven-segment digits: a b c d e f g */
static const unsigned char segs[10] = {
    0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F };

static void digit(int x, int y, int d, unsigned colour)
{
    const int w = 34, h = 62, t = 7;       /* width, height, thickness */
    const int hh = h / 2;
    unsigned char m = segs[d];

    lcd_set_foreground(colour);
    if (m & 0x01) lcd_fillrect(x + t, y, w - 2 * t, t);                    /* a */
    if (m & 0x02) lcd_fillrect(x + w - t, y + t, t, hh - t - t / 2);       /* b */
    if (m & 0x04) lcd_fillrect(x + w - t, y + hh + t / 2, t, hh - t - t / 2); /* c */
    if (m & 0x08) lcd_fillrect(x + t, y + h - t, w - 2 * t, t);            /* d */
    if (m & 0x10) lcd_fillrect(x, y + hh + t / 2, t, hh - t - t / 2);      /* e */
    if (m & 0x20) lcd_fillrect(x, y + t, t, hh - t - t / 2);               /* f */
    if (m & 0x40) lcd_fillrect(x + t, y + hh - t / 2, w - 2 * t, t);       /* g */
}

static void clock_draw(int y, long secs, unsigned colour)
{
    int m = secs / 60, s = secs % 60;
    const int dw = 34, gap = 8, colon = 18;
    int total = 4 * dw + 3 * gap + colon;
    int x = (LCD_WIDTH - total) / 2;

    digit(x, y, (m / 10) % 10, colour);        x += dw + gap;
    digit(x, y, m % 10, colour);               x += dw + gap;
    lcd_set_foreground(colour);
    lcd_fillrect(x + 5, y + 18, 8, 8);
    lcd_fillrect(x + 5, y + 38, 8, 8);         x += colon + gap / 2;
    digit(x, y, s / 10, colour);               x += dw + gap;
    digit(x, y, s % 10, colour);
}

static void draw(bool flash)
{
    const unsigned red = LCD_RGBPACK(255, 107, 90), green = LCD_RGBPACK(90, 200, 160);
    const unsigned grey = LCD_RGBPACK(60, 60, 60), white = LCD_RGBPACK(255, 255, 255);
    unsigned accent = phase == FOCUS ? red : green;
    long left = ticks_left(), total = phase_ticks();
    char buf[48];

    lcd_set_background(LCD_BLACK);
    lcd_clear_display();
    lcd_set_foreground(LCD_RGBPACK(216, 216, 216));
    lcd_fillrect(0, 0, LCD_WIDTH, 30);
    lcd_set_foreground(LCD_BLACK);
    lcd_set_background(LCD_RGBPACK(216, 216, 216));
    lcd_putsxy(10, 7, "Pomodoro");
    lcd_putsxy(LCD_WIDTH - 80, 7, running ? "Running" : "Paused");
    lcd_set_background(LCD_BLACK);

    text_center(40, phase == FOCUS ? "Focus" : phase == SHORT_BREAK
                ? "Short break" : "Long break", accent);
    clock_draw(68, (left + HZ - 1) / HZ, white);

    lcd_set_foreground(grey);
    lcd_fillrect(40, 150, 240, 8);
    lcd_set_foreground(accent);
    if (total > 0)
        lcd_fillrect(40, 150, (int)(240L * (total - left) / total), 8);

    for (int i = 0; i < DOTS; i++)
    {
        lcd_set_foreground(i < done_today ? red : grey);
        lcd_fillrect(104 + i * 16, 176, 10, 10);
    }
    snprintf(buf, sizeof(buf), "Today: %d focus sessions", done_today);
    text_center(198, buf, LCD_RGBPACK(153, 153, 153));
    if (!running && phase == FOCUS)
    {
        snprintf(buf, sizeof(buf), "Wheel: focus %d min", global_settings.pomo_focus);
        text_center(216, buf, LCD_RGBPACK(153, 153, 153));
    }
    if (flash)
    {
        lcd_set_foreground(white);
        lcd_drawrect(2, 2, LCD_WIDTH - 4, LCD_HEIGHT - 4);
        lcd_drawrect(3, 3, LCD_WIDTH - 6, LCD_HEIGHT - 6);
    }
    lcd_update();
}

/* ---- phases ---- */

static void chime(void)
{
    int out = global_settings.pomo_chime;     /* 0 off, 1 buzzer, 2 headphones, 3 both */

    if (!out)
        return;
    for (int i = 0; i < 3; i++)
    {
        if (out == 1 || out == 3)
            piezo_button_beep(true, true);   /* the built-in buzzer */
        if (out == 2 || out == 3)
            beep_play(880, HZ / 5, 1500 * global_settings.pomo_volume);
        sleep(HZ / 3);
    }
}

static void phase_start(int p, bool run)
{
    phase = p;
    running = run;
    paused_left = phase_ticks();
    end_tick = current_tick + paused_left;
}

/* First use: read today's count and stand at the start of a focus period. */
static void pomodoro_ready(void)
{
    if (started)
        return;
    started = true;
    count_load();
    phase_start(FOCUS, false);
}

static void phase_next(void)
{
    if (phase == FOCUS)
    {
        done_today++;
        count_save();
        phase_start(done_today % 4 == 0 ? LONG_BREAK : SHORT_BREAK, true);
    }
    else
        phase_start(FOCUS, true);
    backlight_on();
    chime();
}

/* Moves to the next period when this one has run out. True when it did.
 * Threads switch only where one waits, and the chime waits, so in_poll keeps
 * the screen and the background tick from both taking the same change. */
static bool pomodoro_poll(void)
{
    if (!started || in_poll || !running || !TIME_AFTER(current_tick, end_tick))
        return false;
    in_poll = true;
    phase_next();
    in_poll = false;
    return true;
}

static void pomodoro_request(bool rebuild)
{
    (void)rebuild;
}

static void pomodoro_tick(void)
{
    if (global_settings.feature_pomodoro)
        pomodoro_poll();
}

static struct bg_task pomodoro_task = {
    .name    = "Pomodoro",
    .request = pomodoro_request,
    .tick    = pomodoro_tick,
};

void pomodoro_init(void)
{
    bg_task_init(&pomodoro_task);
}

bool pomodoro_paused(void)
{
    return started && !running;
}

bool pomodoro_time_left(char *buf, int buf_len)
{
    long secs;

    if (!started || !global_settings.feature_pomodoro)
        return false;
    if (!running && paused_left >= phase_ticks())
        return false;                      /* stopped at the start: no timer */
    secs = (ticks_left() + HZ - 1) / HZ;
    snprintf(buf, buf_len, "%ld:%02ld", secs / 60, secs % 60);
    return true;
}

int pomodoro_run(void)
{
    int flash = 0;
    bool focus_changed = false;

    /* Take the theme's status bar off the screen: left on, its skin redraws
     * the header between our frames and the two flash. */
    FOR_NB_SCREENS(i)
        viewportmanager_theme_enable(i, false, NULL);
    lcd_setfont(FONT_UI);
    pomodoro_ready();

    for (;;)
    {
        if (pomodoro_poll())
            flash = 8;
        draw(flash & 1);
        if (flash)
            flash--;

        int act = get_action(CONTEXT_CUSTOM | CONTEXT_STD, HZ / 4);

        switch (act)
        {
            case ACTION_STD_OK:
                if (running)
                {
                    paused_left = ticks_left();
                    running = false;
                }
                else
                {
                    end_tick = current_tick + paused_left;
                    running = true;
                }
                break;
            case ACTION_STD_NEXT:
            case ACTION_STD_NEXTREPEAT:
            case ACTION_STD_PREV:
            case ACTION_STD_PREVREPEAT:
            {
                /* The wheel sets the focus length, before a focus period starts */
                bool up = act == ACTION_STD_NEXT || act == ACTION_STD_NEXTREPEAT;
                int v = global_settings.pomo_focus + (up ? 5 : -5);

                if (!running && phase == FOCUS && paused_left == phase_ticks()
                    && v >= 5 && v <= 60)
                {
                    global_settings.pomo_focus = v;
                    paused_left = phase_ticks();
                    focus_changed = true;
                }
                break;
            }
            case ACTION_STD_CANCEL:            /* Left: reset this period */
                phase_start(phase, false);
                break;
            case ACTION_STD_MENU:              /* Right: skip to the next period */
                phase_start(phase == FOCUS ? SHORT_BREAK : FOCUS, false);
                break;
            case ACTION_STD_QUICKSCREEN:       /* Menu: leave */
                if (focus_changed)
                    settings_save();
                FOR_NB_SCREENS(i)
                    viewportmanager_theme_undo(i, false);
                return GO_TO_PREVIOUS;
            case ACTION_STD_CONTEXT:           /* long press of Play */
                if (focus_changed)
                    settings_save();
                focus_changed = false;
                pomodoro_settings_run();
                lcd_setfont(FONT_UI);
                if (!running)
                    paused_left = phase_ticks();   /* a new length applies */
                break;
        }
    }
}
