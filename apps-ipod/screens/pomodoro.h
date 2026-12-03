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

#endif
