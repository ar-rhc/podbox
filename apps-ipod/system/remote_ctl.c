/***************************************************************************
 * GNU General Public License (version 2+)
 *
 * See remote_ctl.h. Parts: the receive ring (filled by the USB interrupt),
 * the replies, the commands, and the thread that reads a line and runs it.
 ****************************************************************************/
#include "config.h"

#if defined(USB_ENABLE_SERIAL) && defined(HAVE_USBSTACK)

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "system.h"
#include "kernel.h"
#include "file.h"
#include "button.h"
#include "backlight.h"
#include "powermgmt.h"
#include "power.h"
#include "audio.h"
#include "lcd.h"
#include "strlcpy.h"
#include "usb.h"
#include "settings/settings.h"
#include "usbstack/usb_serial.h"
#include "system/live_log.h"
#include "system/volume.h"
#include "system/mods.h"
#include "metadata.h"
#ifdef IPOD_ACCESSORY_PROTOCOL
#include "iap/iap-core.h"
#include "iap/iap-library.h"
#include "playlist.h"
#endif
#include "system/remote_ctl.h"

#define RING_SIZE   2048
#define LINE_MAX    700
#define IDLE_TICKS  (HZ * 10)       /* a copy that goes quiet is dropped */
#define LIGHT_TICKS (HZ * 300)      /* the light stays on this long after a command */

extern struct frame_buffer_t lcd_framebuffer_default;

static uint8_t ring[RING_SIZE];
static volatile unsigned ring_head, ring_tail;
static char line[LINE_MAX];
static char out[1100];
static long remote_stack[1280];

static int put_fd = -1;
static char put_path[MAX_PATH];
static char put_tmp[MAX_PATH + 8];
static uint32_t put_size, put_got, put_crc;
static long put_last;
/* The disk takes a few hundred milliseconds a write: collect before writing */
static uint8_t put_buf[32768];
static uint32_t put_fill;
static long last_command;

/* ---- receive ---- */

/* Counters the heartbeat prints: bytes the USB driver handed over, lines run,
 * and whether the thread is looping. */
unsigned remote_rx_bytes, remote_lines, remote_loops;

static void rx_hook(const unsigned char *data, int length)
{
    remote_rx_bytes += length;
    for (int i = 0; i < length; i++)
    {
        unsigned next = (ring_head + 1) % RING_SIZE;
        if (next == ring_tail)
            return;                 /* full: the sender waits for its ack */
        ring[ring_head] = data[i];
        ring_head = next;
    }
}

/* ---- encoding ---- */

static const char b64[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

static int b64_encode(const uint8_t *in, int n, char *dst)
{
    int o = 0;
    for (int i = 0; i < n; i += 3)
    {
        uint32_t v = in[i] << 16;
        if (i + 1 < n) v |= in[i + 1] << 8;
        if (i + 2 < n) v |= in[i + 2];
        dst[o++] = b64[v >> 18];
        dst[o++] = b64[(v >> 12) & 63];
        dst[o++] = i + 1 < n ? b64[(v >> 6) & 63] : '=';
        dst[o++] = i + 2 < n ? b64[v & 63] : '=';
    }
    return o;
}

static int b64_decode(const char *in, uint8_t *dst, int max)
{
    uint32_t v = 0;
    int bits = 0, o = 0;
    for (; *in && *in != '='; in++)
    {
        const char *p = strchr(b64, *in);
        if (!p)
            return -1;
        v = (v << 6) | (uint32_t)(p - b64);
        bits += 6;
        if (bits >= 8)
        {
            bits -= 8;
            if (o >= max)
                return -1;
            dst[o++] = (v >> bits) & 0xff;
        }
    }
    return o;
}

/* zlib's CRC-32, so the computer can check it with its own */
static uint32_t crc_update(uint32_t crc, const uint8_t *p, int n)
{
    crc = ~crc;
    while (n--)
    {
        crc ^= *p++;
        for (int k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320u & -(crc & 1));
    }
    return ~crc;
}

/* ---- replies ---- */

static void reply(const char *fmt, ...)
{
    va_list ap;
    int n;

    out[0] = '>';
    out[1] = ' ';
    va_start(ap, fmt);
    n = 2 + vsnprintf(out + 2, sizeof(out) - 4, fmt, ap);
    va_end(ap);
    out[n++] = '\n';
    live_log_raw(out, n);
}

static bool send_data(const uint8_t *p, int n)
{
    out[0] = 'd';
    out[1] = ' ';
    int len = 2 + b64_encode(p, n, out + 2);
    out[len++] = '\n';
    return live_log_raw(out, len);
}

/* ---- commands ---- */

static const struct { const char *name; int button; } keys[] = {
    { "menu", BUTTON_MENU },       { "select", BUTTON_SELECT },
    { "play", BUTTON_PLAY },       { "left", BUTTON_LEFT },
    { "right", BUTTON_RIGHT },     { "up", BUTTON_SCROLL_BACK },
    { "down", BUTTON_SCROLL_FWD },
};

static void cmd_key(char *arg)
{
    char *count = strchr(arg, ' ');
    int times = 1;

    if (count)
        *count++ = '\0', times = atoi(count);
    if (times < 1 || times > 50)
        times = 1;
    for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); i++)
    {
        if (strcmp(arg, keys[i].name))
            continue;
        backlight_on();
        reset_poweroff_timer();
        for (int n = 0; n < times; n++)
        {
            int b = keys[i].button;
            if (b == BUTTON_SCROLL_BACK || b == BUTTON_SCROLL_FWD)
                button_queue_post(b, 1 << 24);
            else
            {
                button_queue_post(b, 0);
                sleep(HZ / 20);
                button_queue_post(b | BUTTON_REL, 0);
            }
            sleep(HZ / 20);
        }
        reply("key ok");
        return;
    }
    reply("err key");
}

static void cmd_shot(void)
{
    const fb_data *fb = lcd_framebuffer_default.fb_ptr;
    static uint8_t row[LCD_WIDTH * sizeof(fb_data)];
    uint32_t crc = 0;

    reply("shot %d %d rgb565", LCD_WIDTH, LCD_HEIGHT);
    for (int y = 0; y < LCD_HEIGHT; y++)
    {
        memcpy(row, fb + (size_t)y * LCD_FBWIDTH, sizeof(row));
        crc = crc_update(crc, row, sizeof(row));
        if (!send_data(row, sizeof(row)))
        {
            reply("err shot");
            return;
        }
    }
    reply("end %08lx", (unsigned long)crc);
}

static void cmd_usbmode(char *arg)
{
    int mode;

    if (!strcmp(arg, "charge"))
        mode = USB_MODE_CHARGE;
    else if (!strcmp(arg, "disk"))
        mode = USB_MODE_MASS_STORAGE;
    else
    {
        reply("err usbmode");
        return;
    }
    /* Disk is for this session only: the saved setting stays Charge, so a
     * reboot always brings the serial link back. */
    usb_set_mode(mode);
    if (mode == USB_MODE_CHARGE)
    {
        global_settings.usb_mode = mode;
        settings_save();
    }
    reply("usbmode ok");
    sleep(HZ / 2);
    usb_enable(false);          /* the computer sees the new mode */
    sleep(HZ);
    usb_enable(true);
}

static bool path_ok(const char *p)
{
    return p[0] == '/' && !strstr(p, "..") && strlen(p) < MAX_PATH - 1 &&
           strncmp(p, "/iPod_Control", 13) != 0;
}

static bool put_flush(void)
{
    bool ok = !put_fill || write(put_fd, put_buf, put_fill) == (ssize_t)put_fill;
    put_fill = 0;
    return ok;
}

static void put_abort(void)
{
    put_fill = 0;
    if (put_fd >= 0)
    {
        close(put_fd);
        remove(put_tmp);
        put_fd = -1;
    }
}

static void cmd_put(char *arg)
{
    char *size = strrchr(arg, ' ');

    put_abort();
    if (!size)
    {
        reply("err put");
        return;
    }
    *size++ = '\0';
    if (!path_ok(arg))
    {
        reply("err path");
        return;
    }
    strlcpy(put_path, arg, sizeof(put_path));
    snprintf(put_tmp, sizeof(put_tmp), "%s.part", put_path);
    put_fd = open(put_tmp, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (put_fd < 0)
    {
        reply("err open");
        return;
    }
    put_size = strtoul(size, NULL, 10);
    put_got = put_crc = 0;
    put_fill = 0;
    put_last = current_tick;
    reply("put ok");
}

static void cmd_data(char *arg)
{
    static uint8_t buf[520];
    int n;

    if (put_fd < 0)
    {
        reply("err nodata");
        return;
    }
    n = b64_decode(arg, buf, sizeof(buf));
    if (n >= 0 && put_fill + n > sizeof(put_buf) && !put_flush())
        n = -1;
    if (n < 0)
    {
        put_abort();
        reply("err write");
        return;
    }
    memcpy(put_buf + put_fill, buf, n);
    put_fill += n;
    put_crc = crc_update(put_crc, buf, n);
    put_got += n;
    put_last = current_tick;
    reply("a %lu", (unsigned long)put_got);
}

static void cmd_end(char *arg)
{
    char prev[MAX_PATH + 8];
    size_t len = strlen(put_path);

    if (put_fd < 0)
    {
        reply("err noput");
        return;
    }
    if (!put_flush())
        put_got = 0;
    close(put_fd);
    put_fd = -1;
    if (put_got != put_size || strtoul(arg, NULL, 16) != put_crc)
    {
        remove(put_tmp);
        reply("err crc got=%lu crc=%08lx", (unsigned long)put_got,
              (unsigned long)put_crc);
        return;
    }
    /* A firmware keeps its predecessor, in case the new one will not start */
    if (len >= 12 && !strcmp(put_path + len - 12, "rockbox.ipod"))
    {
        snprintf(prev, sizeof(prev), "%s.prev", put_path);
        remove(prev);
        rename(put_path, prev);
    }
    else
        remove(put_path);
    if (rename(put_tmp, put_path) < 0)
    {
        reply("err rename");
        return;
    }
    reply("end ok %lu", (unsigned long)put_got);
}

static void cmd_get(char *arg)
{
    static uint8_t buf[384];
    uint32_t crc = 0;
    off_t size;
    int fd, n;

    if (!path_ok(arg) || (fd = open(arg, O_RDONLY)) < 0)
    {
        reply("err open");
        return;
    }
    size = ffilesize(fd);
    reply("get %ld", (long)size);
    while ((n = read(fd, buf, sizeof(buf))) > 0)
    {
        crc = crc_update(crc, buf, n);
        if (!send_data(buf, n))
        {
            close(fd);
            reply("err get");
            return;
        }
    }
    close(fd);
    reply("end %08lx", (unsigned long)crc);
}

/* ---- playback: what is playing, and the transport ---- */

/* One text field of a reply: tabs and line ends would split the reply, so
 * they become spaces. */
static void clean(char *dst, size_t size, const char *src)
{
    size_t i = 0;

    for (; src && src[i] && i + 1 < size; i++)
        dst[i] = (src[i] == '\t' || src[i] == '\n' || src[i] == '\r') ? ' ' : src[i];
    dst[i] = '\0';
}

/* now <state> <elapsed ms> <length ms> <volume>TAB title TAB artist TAB album
 * state: 0 stopped, 1 playing, 2 paused. Without a track: "now 0 0 0 <vol>". */
static void cmd_now(void)
{
    struct mp3entry *id3 = audio_current_track();
    int st = audio_status();
    int state = (st & AUDIO_STATUS_PAUSE) ? 2 : (st & AUDIO_STATUS_PLAY) ? 1 : 0;
    char title[96], artist[64], album[64];
    const char *name;

    if (!id3 || !state)
    {
        reply("now 0 0 0 %d", global_status.volume);
        return;
    }
    name = id3->title;
    if (!name || !*name)
    {
        name = strrchr(id3->path, '/');
        name = name ? name + 1 : id3->path;
    }
    clean(title, sizeof(title), name);
    clean(artist, sizeof(artist), id3->artist);
    clean(album, sizeof(album), id3->album);
    reply("now %d %lu %lu %d\t%s\t%s\t%s", state,
          (unsigned long)id3->elapsed, (unsigned long)id3->length,
          global_status.volume, title, artist, album);
}

/* play | pause | toggle | next | prev | vol <steps> */
static void cmd_transport(const char *cmd, const char *arg)
{
    int st = audio_status();
    bool playing = st & AUDIO_STATUS_PLAY;
    bool paused = st & AUDIO_STATUS_PAUSE;

    if (!strcmp(cmd, "vol"))
    {
        int steps = atoi(arg);

        if (steps < -20) steps = -20;
        if (steps > 20) steps = 20;
        adjust_volume(steps);
        reply("vol %d", global_status.volume);
        return;
    }
    if (!playing)
    {
        reply("err nothing playing");
        return;
    }
    if (!strcmp(cmd, "next"))
        audio_next();
    else if (!strcmp(cmd, "prev"))
        audio_prev();
    else if (!strcmp(cmd, "pause") || (!strcmp(cmd, "toggle") && !paused))
        audio_pause();
    else
        audio_resume();                 /* play, or toggle while paused */
    reply("ok");
}

/* ---- settings: setting <name> | set <name> <value> | settings ---- */

/* Only these may be read or changed here. A setting that would cut this link
 * (USB Mode, USB Serial Log) is left out on purpose; usbmode has its own
 * command. reboot: it takes effect at the next start. */
static const struct { const char *name; bool reboot; } switchable[] = {
    { "usb-dac", true },            /* the USB Sound Card row */
    { "feature videos", false },
    { "feature arcade", false },
    { "feature pomodoro", false },
};

static int switchable_index(const char *name)
{
    for (unsigned i = 0; i < sizeof(switchable) / sizeof(switchable[0]); i++)
        if (!strcmp(name, switchable[i].name))
            return i;
    return -1;
}

static void setting_reply(const char *verb, int i)
{
    const struct settings_list *st = find_setting_by_cfgname(switchable[i].name);
    char value[24];

    if (!st)
    {
        reply("err no setting");
        return;
    }
    cfg_to_string(st, value, sizeof(value));
    reply("%s %s = %s%s", verb, switchable[i].name, value,
          switchable[i].reboot ? " (reboot to apply)" : "");
}

static void cmd_settings(void)
{
    for (unsigned i = 0; i < sizeof(switchable) / sizeof(switchable[0]); i++)
        setting_reply("setting", i);
    reply("end");
}

/* The name may hold a space ("feature videos"): the value is the last word. */
static void cmd_setting(bool write, char *arg)
{
    char *value = NULL;
    bool theme = false;
    int i;

    if (write)
    {
        value = strrchr(arg, ' ');
        if (!value)
        {
            reply("err usage: set <name> <value>");
            return;
        }
        *value++ = '\0';
    }
    i = switchable_index(arg);
    if (i < 0)
    {
        reply("err not switchable (see: settings)");
        return;
    }
    if (write)
    {
        if (!string_to_cfg(arg, value, &theme))
        {
            reply("err bad value");
            return;
        }
        settings_save();
    }
    setting_reply(write ? "set" : "setting", i);
}

/* ---- library: lib reset | count <type> | name <type> <first> <n> |
 *      select <type> <index> | up <type> ----
 * The browser a car uses over the dock connector (iap/iap-library.c), driven
 * from this link. Types: 1 playlist, 2 artist, 3 album, 4 genre, 5 track.
 * select on an artist, album or genre narrows the lists below it; select on a
 * track (5) plays it; up goes back a level. Lists build in the background, so
 * a call waits for them (up to 15 s). */
#ifdef IPOD_ACCESSORY_PROTOCOL
#define LIB_UP 0xFFFFFFFFu
static bool lib_claimed;

static bool lib_ready(void)
{
    long until = current_tick + 15 * HZ;

    if (iap_accessory_present())
    {
        reply("err a dock is connected");
        return false;
    }
    if (!lib_claimed)
    {
        iap_library_claim(IAP_LIBRARY_REMOTE);
        lib_claimed = true;
    }
    while (iap_library_building() && TIME_BEFORE(current_tick, until))
        sleep(HZ / 10);
    return true;
}

static void lib_release(void)
{
    if (lib_claimed)
    {
        iap_library_close(IAP_LIBRARY_REMOTE);
        lib_claimed = false;
    }
}

static void cmd_lib(char *arg)
{
    char *sub = arg, *rest = strchr(arg, ' ');
    unsigned long v[3] = { 0, 0, 0 };
    int n = 0;

    if (rest)
        *rest++ = '\0';
    for (; rest && *rest && n < 3; n++)
    {
        v[n] = strtoul(rest, &rest, 10);
        while (*rest == ' ')
            rest++;
    }
    if (!lib_ready())
        return;

    if (!strcmp(sub, "reset"))
    {
        iap_library_reset();
        reply("ok");
    }
    else if (!strcmp(sub, "count") && n >= 1)
    {
        uint32_t count;

        if (iap_library_count(v[0], &count))
            reply("lib count %lu %lu", v[0], (unsigned long)count);
        else
            reply("err no list");
    }
    else if (!strcmp(sub, "name") && n >= 3)
    {
        char name[80];

        if (v[2] > 8)
            v[2] = 8;
        for (unsigned long i = 0; i < v[2]; i++)
        {
            if (!iap_library_name(v[0], v[1] + i, name, sizeof(name)))
                break;
            for (char *p = name; *p; p++)
                if (*p == '\t' || *p == '\n' || *p == '\r')
                    *p = ' ';
            reply("lib %lu\t%s", v[1] + i, name);
        }
        reply("end");
    }
    else if (!strcmp(sub, "select") && n >= 2)
    {
        if (v[0] == 5 && iap_library_tracks_are_queue())
            reply(v[1] < (unsigned long)playlist_amount() && iap_skip_to(v[1])
                  ? "ok" : "err bad index");
        else
        {
            bool ok = iap_library_select(v[0], v[1], IAP_LIBRARY_SORT_DEFAULT);

            while (iap_library_building())
                sleep(HZ / 10);
            reply(ok ? "ok" : "err bad selection");
        }
    }
    else if (!strcmp(sub, "up") && n >= 1)
        reply(iap_library_select(v[0], LIB_UP, IAP_LIBRARY_SORT_DEFAULT)
              ? "ok" : "err");
    else
        reply("err usage: lib reset|count <type>|name <type> <first> <n>|select <type> <index>|up <type>");
}
#endif

/* mods | mod <folder> on|off: the data packs in /Mods */
static void cmd_mods(char *arg, bool set)
{
    static struct mod list[MODS_MAX];
    int n = mods_scan(list, MODS_MAX);

    if (set)
    {
        char *state = strrchr(arg, ' ');
        bool ok = false;

        if (state)
        {
            *state++ = '\0';
            for (int i = 0; i < n; i++)
                if (!strcmp(list[i].dir, arg)
                    && (!strcmp(state, "on") || !strcmp(state, "off")))
                    ok = mods_set_enabled(arg, !strcmp(state, "on"));
        }
        reply(ok ? "ok" : "err no such mod or value");
        return;
    }
    for (int i = 0; i < n; i++)
        reply("mod %s\t%s\t%s\t%s\t%s", list[i].dir, list[i].name,
              list[i].kind, list[i].version, list[i].enabled ? "on" : "off");
    reply("end");
}

static void run_line(char *l)
{
    char *arg = strchr(l, ' ');

    last_command = current_tick;
    backlight_on();

    if (arg)
        *arg++ = '\0';
    else
        arg = l + strlen(l);

    if (!strcmp(l, "d"))
        cmd_data(arg);
    else if (!strcmp(l, "end"))
        cmd_end(arg);
    else if (!strcmp(l, "ping"))
        reply("pong");
    else if (!strcmp(l, "status"))
        reply("status batt=%d charger=%d usb_mode=%d audio=%d up_ms=%lu",
              battery_level(), charger_inserted() ? 1 : 0,
              global_settings.usb_mode, audio_status(),
              (unsigned long)(current_tick * 1000 / HZ));
    else if (!strcmp(l, "now"))
        cmd_now();
    else if (!strcmp(l, "play") || !strcmp(l, "pause") || !strcmp(l, "toggle")
             || !strcmp(l, "next") || !strcmp(l, "prev") || !strcmp(l, "vol"))
        cmd_transport(l, arg);
#ifdef IPOD_ACCESSORY_PROTOCOL
    else if (!strcmp(l, "lib"))
        cmd_lib(arg);
#endif
    else if (!strcmp(l, "mods"))
        cmd_mods(arg, false);
    else if (!strcmp(l, "mod"))
        cmd_mods(arg, true);
    else if (!strcmp(l, "settings"))
        cmd_settings();
    else if (!strcmp(l, "setting"))
        cmd_setting(false, arg);
    else if (!strcmp(l, "set"))
        cmd_setting(true, arg);
    else if (!strcmp(l, "key"))
        cmd_key(arg);
    else if (!strcmp(l, "shot"))
        cmd_shot();
    else if (!strcmp(l, "usbmode"))
        cmd_usbmode(arg);
    else if (!strcmp(l, "reboot"))
    {
        reply("reboot ok");
        sleep(HZ / 2);
        sys_reboot();
    }
    else if (!strcmp(l, "put"))
        cmd_put(arg);
    else if (!strcmp(l, "get"))
        cmd_get(arg);
    else
        reply("err unknown");
}

static void remote_thread(void)
{
    unsigned used = 0;
    long last_light = 0;

    for (;;)
    {
        remote_loops++;
        if (!live_log_on())
        {
#ifdef IPOD_ACCESSORY_PROTOCOL
            lib_release();
#endif
            put_abort();
            ring_tail = ring_head;
            used = 0;
            sleep(HZ);
            continue;
        }
        if (ring_tail == ring_head)
        {
            /* Whoever is steering the player is watching its screen */
            if (last_command &&
                !TIME_AFTER(current_tick, last_command + LIGHT_TICKS) &&
                TIME_AFTER(current_tick, last_light + HZ * 2))
            {
                backlight_on();
                last_light = current_tick;
            }
            if (put_fd >= 0 && TIME_AFTER(current_tick, put_last + IDLE_TICKS))
                put_abort();
            sleep(1);
            continue;
        }
        char c = ring[ring_tail];
        ring_tail = (ring_tail + 1) % RING_SIZE;
        if (c == '\r')
            continue;
        if (c != '\n')
        {
            if (used < LINE_MAX - 1)
                line[used++] = c;
            else
                used = LINE_MAX;     /* too long: dropped at its newline */
            continue;
        }
        if (used < LINE_MAX)
        {
            line[used] = '\0';
            if (used)
            {
                remote_lines++;
                run_line(line);
            }
        }
        used = 0;
    }
}

void remote_ctl_init(void)
{
    usb_serial_rx_hook = rx_hook;
    if (!create_thread(remote_thread, remote_stack, sizeof(remote_stack), 0,
                       "remote" IF_PRIO(, PRIORITY_BACKGROUND) IF_COP(, CPU)))
        remote_loops = ~0u;             /* no free thread slot: the heartbeat shows it */
}

#else
#include "system/remote_ctl.h"
void remote_ctl_init(void) {}
#endif
