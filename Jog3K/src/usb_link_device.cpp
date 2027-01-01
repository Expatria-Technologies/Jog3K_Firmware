#if !JOG3K_USB_HOST

#include <Arduino.h>
#include <hardware/resets.h>
#include <tusb.h>

#include "usb_link.h"

static const uint32_t USB_OFF_MS = 500;

// Runs before the core starts USB. A restart by the debugger, as after flashing, leaves the USB
// hardware on, so a PC may not notice that the pendant has gone. Stay off the bus long enough for that.
void initVariant() {
  reset_block_num(RESET_USBCTRL);
  delay(USB_OFF_MS);
}

void usbLinkBegin() {
  Serial.begin(115200);
}

void usbLinkTask() {
  // The core services USB from an interrupt.
}

usb_state_t usbLinkState() {
  if (Serial)
    return USB_READY;
  if (tud_mounted())
    return USB_PORT_CLOSED;
  return tud_connected() ? USB_NOT_READY : USB_NO_SIGNAL;
}

int usbLinkRead() {
  return Serial.available() ? Serial.read() : -1;
}

size_t usbLinkWrite(const uint8_t *data, size_t len) {
  const size_t space = Serial.availableForWrite();
  if (len > space)
    len = space;
  return len ? Serial.write(data, len) : 0;
}

void usbLinkCounts(uint32_t &sent, uint32_t &resent) {
  sent = resent = 0;
}

void usbLinkDropLine() {
  // Nothing is sent again here.
}

#endif
