/***************************************************************************
 * GNU General Public License (version 2+)
 *
 * Mods: data packs in /Mods/<folder>/ with a mod.cfg:
 *     name: Bird songs
 *     kind: deck
 *     version: 1
 * A mod is data, never code. This only finds them and keeps each one's
 * on/off switch (.rockbox/mods.cfg, a line "<folder>=off" per disabled mod);
 * the features that read a kind of mod come later. Nothing is read at boot:
 * the folder is scanned when the Mods screen opens or the serial link asks.
 ****************************************************************************/
#ifndef _MODS_H_
#define _MODS_H_

#include <stdbool.h>

#define MODS_MAX 24

struct mod {
    char dir[32];       /* the folder name under /Mods */
    char name[32];
    char kind[16];
    char version[12];
    bool enabled;
};

/* Fills out[] and returns how many; 0 when there is no /Mods folder. */
int mods_scan(struct mod *out, int max);

/* Turns a mod on or off and saves it. */
bool mods_set_enabled(const char *dir, bool on);

/* Settings > Features > Mods. Returns 0, or MENU_ATTACHED_USB. */
int mods_screen(void);

#endif
