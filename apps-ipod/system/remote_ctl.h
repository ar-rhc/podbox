/***************************************************************************
 * GNU General Public License (version 2+)
 *
 * Commands from a computer over the USB serial port, for tools/podctl.py:
 * press keys, take a screenshot, switch the USB mode, restart the player and
 * copy files either way. Live only while USB Serial Log is on. One line a
 * command, one line back starting "> "; file and picture data are "d " lines
 * of base64.
 *
 *   ping | status | key <name> [n] | shot | usbmode charge|disk | reboot
 *   put <path> <size>  then  d <base64> ... then  end <crc32>
 *   get <path>
 ****************************************************************************/
#ifndef REMOTE_CTL_H
#define REMOTE_CTL_H

void remote_ctl_init(void);

#endif
