#if !JOG3K_USB_HOST

#include <Arduino.h>

#include "usb_link.h"

void usbLinkBegin() {
  Serial.begin(115200);
}

void usbLinkTask() {
  // The core services USB from an interrupt.
}

bool usbLinkConnected() {
  return Serial;  // true while the PC has the port open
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

#endif
