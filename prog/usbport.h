/* SPDX-License-Identifier: GPL-3.0-only
 *
 * usbport: which USB port of the deck a mounted stick is in, told as the core and the stock udev rule (90-usb-caution.rules) do:
 * from the block device's sysfs path. Without the stick's library: opening that makes the core take the stick for one being
 * ejected (phrase-jump.c, ensure_lib).
 */
#ifndef PJ_USBPORT_H
#define PJ_USBPORT_H

/* ".../usb1/1-1/1-1:1.0/host0/...": the USB device two levels above the SCSI host. 1-1 and 3-1 are port 1, 2-1 and 4-1 port 2;
 * 0 = anything else (behind a hub, not a USB disk). Pure. */
int usbport_of_sysfs(const char *real);
/* The port of the stick mounted at root; 0 = not known. Reads mounts ("/proc/mounts") and sysblock ("/sys/class/block"). */
int usbport_of_mount(const char *root, const char *mounts, const char *sysblock);

#endif
