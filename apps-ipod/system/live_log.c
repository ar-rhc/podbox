/***************************************************************************
 * GNU General Public License (version 2+)
 *
 * See live_log.h. The USB serial driver owns the transfer; this formats a
 * line outside any lock and hands it over with interrupts off, since the
 * driver's send buffer is also moved by the USB interrupt.
 ****************************************************************************/
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "config.h"
#include "system.h"
#include "kernel.h"
#include "usb.h"
#include "debug.h"
#include "thread.h"
#include "powermgmt.h"
#include "power.h"
#include "system/live_log.h"

#if defined(USB_ENABLE_SERIAL) && defined(HAVE_USBSTACK)
#include "usbstack/usb_serial.h"

bool live_log_on(void)
{
    return usb_get_serial();
}

static void live_log_send(const char *line, int len)
{
    int level = disable_irq_save();
    usb_serial_send((const unsigned char *)line, len);
    restore_irq(level);
}
#else
/* A build without the serial driver prints to the host's console, which the
 * simulator has and the other player does not. */
bool live_log_on(void)
{
#ifdef SIMULATOR
    return true;
#else
    return false;
#endif
}

static void live_log_send(const char *line, int len)
{
    (void)len;
#ifdef SIMULATOR
    debugf("%s", line);
#else
    (void)line;
#endif
}
#endif

void live_log(const char *fmt, ...)
{
    char line[160];
    va_list ap;
    int n;

    if (!live_log_on())
        return;

    n = snprintf(line, sizeof(line), "%lu ", (unsigned long)(current_tick *
                                                              1000 / HZ));
    va_start(ap, fmt);
    n += vsnprintf(line + n, sizeof(line) - n - 1, fmt, ap);
    va_end(ap);
    if (n > (int)sizeof(line) - 2)
        n = sizeof(line) - 2;
    line[n++] = '\n';
    line[n] = '\0';
    live_log_send(line, n);
}

static long heartbeat_stack[768];

static void heartbeat_thread(void)
{
    for (;;)
    {
        sleep(HZ * 2);
        live_log("hb batt=%d charger=%d cpu_hz=%ld", battery_level(),
                 charger_inserted() ? 1 : 0, cpu_frequency);
    }
}

void live_log_init(void)
{
    create_thread(heartbeat_thread, heartbeat_stack, sizeof(heartbeat_stack),
                  0, "livelog" IF_PRIO(, PRIORITY_BACKGROUND) IF_COP(, CPU));
}
