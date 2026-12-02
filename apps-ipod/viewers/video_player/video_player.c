/* Core entry for the hardware H.264 player, ported from the h264_player
 * plugin (Copyright (C) 2025-2026 David Cormier, GPL v2 or later). */
#include "config.h"
#include "audio.h"
#include "buflib.h"
#include "core_alloc.h"
#include "kernel.h"
#include "button.h"
#include "splash.h"
#include "action.h"
#include "root_menu.h"
#include "draw/viewport.h"
#include "lcd.h"
#include "video_playback.h"
#include "video_player.h"

int video_player(const char *path)
{
    size_t size = 0;
    int handle, result;
    void *buffer;

    if (path == NULL || path[0] == '\0')
        return GO_TO_PREVIOUS;

    audio_stop();
    handle = core_alloc_maximum(&size, &buflib_ops_locked);
    buffer = handle > 0 ? core_get_data(handle) : NULL;
    if (buffer == NULL || size == 0)
    {
        splash(HZ * 2, "Not enough video memory");
        return GO_TO_PREVIOUS;
    }

    /* The video owns the whole screen: drop the status bar and backdrop so
     * the UI thread stops redrawing them over the picture. */
    struct viewport vp;
    viewportmanager_theme_enable(SCREEN_MAIN, false, &vp);
    lcd_set_backdrop(NULL);
    result = video_h264_play(path, buffer, size);
    viewportmanager_theme_undo(SCREEN_MAIN, true);
    button_clear_queue();
    core_free(handle);
    return result == 2 ? GO_TO_ROOT : GO_TO_PREVIOUS;
}
