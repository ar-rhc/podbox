/***************************************************************************
 * GNU General Public License (version 2+)
 *
 * See mods.h.
 ****************************************************************************/
#include "config.h"
#include <stdio.h>
#include <string.h>
#include "kernel.h"
#include "root_menu.h"
#include "dir.h"
#include "file.h"
#include "lang.h"
#include "rbpaths.h"
#include "widgets/list.h"
#include "widgets/splash.h"
#include "input/action.h"
#include "system/mods.h"

#define MODS_DIR "/Mods"
#define STATE_FILE ROCKBOX_DIR "/mods.cfg"

/* The state file as text, with a newline in front so every entry is
 * "\n<folder>=off\n". */
static int state_read(char *buf, int size)
{
    int fd = open(STATE_FILE, O_RDONLY);
    int n = 0;

    buf[0] = '\n';
    if (fd >= 0)
    {
        n = read(fd, buf + 1, size - 3);
        close(fd);
        if (n < 0)
            n = 0;
    }
    buf[1 + n] = '\n';
    buf[2 + n] = '\0';
    return 1 + n;
}

static bool is_off(const char *state, const char *dir)
{
    char needle[48];

    snprintf(needle, sizeof(needle), "\n%s=off\n", dir);
    return strstr(state, needle) != NULL;
}

/* "key: value" lines; fields the file lacks keep what the caller put in */
static void cfg_read(const char *path, struct mod *m)
{
    char buf[400], *line, *next;
    int fd = open(path, O_RDONLY);
    int n;

    if (fd < 0)
        return;
    n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n <= 0)
        return;
    buf[n] = '\0';
    for (line = buf; line && *line; line = next)
    {
        char *val;

        next = strchr(line, '\n');
        if (next)
            *next++ = '\0';
        val = strchr(line, ':');
        if (!val)
            continue;
        *val++ = '\0';
        while (*val == ' ' || *val == '\t')
            val++;
        for (char *e = val + strlen(val); e > val && (e[-1] == '\r' || e[-1] == ' '); )
            *--e = '\0';
        if (!strcmp(line, "name"))
            strlcpy(m->name, val, sizeof(m->name));
        else if (!strcmp(line, "kind"))
            strlcpy(m->kind, val, sizeof(m->kind));
        else if (!strcmp(line, "version"))
            strlcpy(m->version, val, sizeof(m->version));
    }
}

int mods_scan(struct mod *out, int max)
{
    char state[600], path[80];
    DIR *d = opendir(MODS_DIR);
    struct dirent *e;
    int count = 0;

    if (!d)
        return 0;
    state_read(state, sizeof(state));
    while (count < max && (e = readdir(d)) != NULL)
    {
        struct mod *m = &out[count];

        if (e->d_name[0] == '.' || strlen(e->d_name) >= sizeof(m->dir))
            continue;
        snprintf(path, sizeof(path), MODS_DIR "/%s/mod.cfg", e->d_name);
        if (!file_exists(path))
            continue;
        memset(m, 0, sizeof(*m));
        strlcpy(m->dir, e->d_name, sizeof(m->dir));
        strlcpy(m->name, e->d_name, sizeof(m->name));
        strlcpy(m->kind, "data", sizeof(m->kind));
        cfg_read(path, m);
        m->enabled = !is_off(state, m->dir);
        count++;
    }
    closedir(d);
    return count;
}

bool mods_set_enabled(const char *dir, bool on)
{
    char state[600], out[600];
    char needle[48];
    const char *p;
    int nlen, o = 0, fd;

    state_read(state, sizeof(state));
    nlen = snprintf(needle, sizeof(needle), "%s=off", dir);
    /* Every entry but this folder's, one per line */
    for (p = state + 1; *p; )
    {
        const char *nl = strchr(p, '\n');
        int len = nl ? nl - p : (int)strlen(p);

        if (len > 0 && !(len == nlen && !strncmp(p, needle, len))
            && o + len + 1 < (int)sizeof(out))
        {
            memcpy(out + o, p, len);
            o += len;
            out[o++] = '\n';
        }
        p += len + (nl ? 1 : 0);
    }
    if (!on && o + nlen + 2 < (int)sizeof(out))
        o += snprintf(out + o, sizeof(out) - o, "%s\n", needle);
    fd = open(STATE_FILE, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0)
        return false;
    write(fd, out, o);
    close(fd);
    return true;
}

/* ---- the screen ---- */

static struct mod shown[MODS_MAX];
static int shown_count;

static const char *mod_row(int selected, void *data, char *buf, size_t size)
{
    const struct mod *m = &shown[selected];

    (void)data;
    snprintf(buf, size, "%s (%s): %s", m->name, m->kind,
             m->enabled ? "On" : "Off");
    return buf;
}

static int mod_action(int action, struct gui_synclist *lists)
{
    if (action == ACTION_STD_OK)
    {
        int i = gui_synclist_get_sel_pos(lists);

        if (i >= 0 && i < shown_count
            && mods_set_enabled(shown[i].dir, !shown[i].enabled))
            shown[i].enabled = !shown[i].enabled;
        return ACTION_REDRAW;
    }
    return action;
}

int mods_screen(void)
{
    struct simplelist_info info;

    shown_count = mods_scan(shown, MODS_MAX);
    if (!shown_count)
    {
        splashf(HZ * 2, "No mods: put them in /Mods/<name>/mod.cfg");
        return 0;
    }
    simplelist_info_init(&info, str(LANG_MODS), shown_count, NULL);
    info.get_name = mod_row;
    info.action_callback = mod_action;
    return simplelist_show_list(&info) ? MENU_ATTACHED_USB : 0;
}
