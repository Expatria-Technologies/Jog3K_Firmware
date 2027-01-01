#ifndef USB_LINK_H_
#define USB_LINK_H_

#include <stddef.h>
#include <stdint.h>

#include "machine_status.h"

// The USB serial connection to the controller. JOG3K_USB_HOST selects one of the two
// implementations when compiling, see platformio.ini. Nothing else may depend on the USB role.
//
//   usb_link_host.cpp    the pendant is the USB host, for the S3 mini bridge
//   usb_link_device.cpp  the pendant is a USB serial port, for a PC and the Python test app

void usbLinkBegin();

/// Has to be called continuously.
void usbLinkTask();

/// USB_READY when messages can be exchanged.
usb_state_t usbLinkState();

/// Returns the next received byte or -1.
int usbLinkRead();

/// Takes a line with its newline, or real-time characters. Never blocks, returns the number of bytes
/// accepted. As host that is all or nothing, and the bridge has to confirm them.
size_t usbLinkWrite(const uint8_t *data, size_t len);

/// Packets sent to the bridge, and how many of those were sent again. Both 0 as device.
void usbLinkCounts(uint32_t &sent, uint32_t &resent);

/// Call it when queued lines are dropped: a line that is not confirmed is then not sent again.
void usbLinkDropLine();

#endif
