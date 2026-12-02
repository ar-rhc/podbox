/***************************************************************************
 * GNU General Public License (version 2+)
 *
 * A live line of metrics to the computer, over the USB cable, for working out
 * where a running player spends its time. tools/livelog.py reads it.
 ****************************************************************************/
#ifndef LIVE_LOG_H
#define LIVE_LOG_H

#include <stdbool.h>

/* Starts the heartbeat: a line every two seconds, so a reader can tell the
 * link is up. Called once at boot. */
void live_log_init(void);

/* True while a computer could be reading. Test it before measuring anything
 * that costs time. */
bool live_log_on(void);

/* One printf-style line: "tag key=value ...". The player's clock in ms is put
 * in front. Never blocks; a line that does not fit the send buffer is lost. */
void live_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

/* Sends a finished line (ending in a newline) as it is, waiting up to two
 * seconds for room. False if it was not sent. For replies to commands. */
bool live_log_raw(const char *line, int len);

#endif
