/***************************************************************************
 * GNU General Public License (version 2+)
 *
 * Simulator only: reads commands from standard input, one per line, and
 * presses the player's keys for them, so tools/devconsole.py can drive it.
 *
 *   key <menu|select|play|left|right|up|down> [times]
 *
 * A key goes in as the SDL key event the keyboard would have sent.
 ****************************************************************************/
#include "config.h"

#ifdef SIMULATOR

#include <SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const struct { const char *name; SDL_Keycode key; } keys[] = {
    { "menu", SDLK_ESCAPE },  { "select", SDLK_RETURN },
    { "play", SDLK_SPACE },   { "left", SDLK_LEFT },
    { "right", SDLK_RIGHT },  { "up", SDLK_UP },
    { "down", SDLK_DOWN },
};

static void press(SDL_Keycode key)
{
    SDL_Event ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = SDL_KEYDOWN;
    ev.key.state = SDL_PRESSED;
    ev.key.keysym.sym = key;
    SDL_PushEvent(&ev);
    SDL_Delay(40);
    ev.type = SDL_KEYUP;
    ev.key.state = SDL_RELEASED;
    SDL_PushEvent(&ev);
    SDL_Delay(40);
}

static int control_thread(void *arg)
{
    char line[64];
    (void)arg;

    while (!SDL_WasInit(SDL_INIT_VIDEO))
        SDL_Delay(200);

    while (fgets(line, sizeof(line), stdin))
    {
        char name[16];
        int times = 1;

        if (sscanf(line, "key %15s %d", name, &times) < 1)
            continue;
        for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); i++)
            if (!strcmp(name, keys[i].name))
                for (int n = 0; n < times && n < 50; n++)
                    press(keys[i].key);
    }
    return 0;
}

/* Runs before main(): the thread waits for SDL itself. */
__attribute__((constructor))
static void control_start(void)
{
    SDL_Thread *t = SDL_CreateThread(control_thread, "control", NULL);
    if (t)
        SDL_DetachThread(t);
}

#endif /* SIMULATOR */
