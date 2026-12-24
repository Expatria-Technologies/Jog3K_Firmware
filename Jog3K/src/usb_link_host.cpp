#if JOG3K_USB_HOST

#include <Arduino.h>
#include <Adafruit_TinyUSB.h>

#include "usb_link.h"

#ifndef USE_TINYUSB_HOST
#error "JOG3K_USB_HOST needs USE_TINYUSB_HOST, see platformio.ini"
#endif

static Adafruit_USBH_Host usb_host;
static int mounted_idx = -1;

// TinyUSB sets DTR and RTS in one request when it mounts the port (CFG_TUH_CDC_LINE_CONTROL_ON_ENUM).
// Leave them alone: the ESP32-S3 USB Serial/JTAG port resets the chip when only RTS is set.
extern "C" void tuh_cdc_mount_cb(uint8_t idx) {
  if (mounted_idx < 0)
    mounted_idx = idx;
  Serial1.printf("USB serial device %u connected\n", idx);
}

extern "C" void tuh_cdc_umount_cb(uint8_t idx) {
  if (mounted_idx == idx)
    mounted_idx = -1;
  Serial1.printf("USB serial device %u disconnected\n", idx);
}

void usbLinkBegin() {
  usb_host.begin(0);
}

void usbLinkTask() {
  usb_host.task(0);
  if (mounted_idx >= 0)
    tuh_cdc_write_flush(mounted_idx);
}

static bool connected() {
  return mounted_idx >= 0 && tuh_cdc_mounted(mounted_idx);
}

usb_state_t usbLinkState() {
  return connected() ? USB_READY : USB_NO_DEVICE;
}

int usbLinkRead() {
  uint8_t c;
  return connected() && tuh_cdc_read(mounted_idx, &c, 1) == 1 ? c : -1;
}

size_t usbLinkWrite(const uint8_t *data, size_t len) {
  return connected() ? tuh_cdc_write(mounted_idx, data, len) : 0;
}

#endif
