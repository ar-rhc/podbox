/***************************************************************************
 * GNU General Public License (version 2+)
 *
 * The Pomodoro timer screen: focus, short break, long break. The timer runs
 * while the screen is open and stops when it closes.
 ****************************************************************************/
#ifndef _POMODORO_H_
#define _POMODORO_H_

/* Runs until Back or Menu; returns the root menu's GO_TO_PREVIOUS. */
int pomodoro_run(void);
/* Registers the timer's background tick. Once at startup, before bg_task_start(). */
void pomodoro_init(void);
/* "12:30" in buf, false when no timer is running or paused part-way (or the
 * Pomodoro switch is off). */
bool pomodoro_time_left(char *buf, int buf_len);
bool pomodoro_paused(void);
void pomodoro_settings_run(void);   /* the settings menu, in general_settings.c */

#endif
