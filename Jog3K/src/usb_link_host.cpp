#if JOG3K_USB_HOST

#include <Arduino.h>
#include <Adafruit_TinyUSB.h>

#include "packet_link.h"
#include "usb_link.h"

#ifndef USE_TINYUSB_HOST
#error "JOG3K_USB_HOST needs USE_TINYUSB_HOST, see platformio.ini"
#endif

static Adafruit_USBH_Host usb_host;
static int mounted_idx = -1;

class CdcPort : public PacketLink::Port {
public:
  size_t space() override { return tuh_cdc_write_available(mounted_idx); }
  bool empty() override { return space() >= CFG_TUH_CDC_TX_BUFSIZE; }
  void write(const uint8_t *data, size_t len) override { tuh_cdc_write(mounted_idx, data, len); }
  void clear() override { tuh_cdc_write_clear(mounted_idx); }
};

static CdcPort port;
static PacketLink packets(port);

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

static bool connected() {
  return mounted_idx >= 0 && tuh_cdc_mounted(mounted_idx);
}

void usbLinkTask() {
  static bool was_connected = false;
  uint8_t c;

  usb_host.task(0);

  const bool is_connected = connected();
  const uint32_t now = millis();
  if (is_connected && !was_connected)
    packets.restart(now);
  was_connected = is_connected;
  if (!is_connected)
    return;

  while (packets.canReceive() && tuh_cdc_read(mounted_idx, &c, 1) == 1)
    packets.receive(c, now);
  packets.poll(now);
  tuh_cdc_write_flush(mounted_idx);
}

usb_state_t usbLinkState() {
  return !connected() ? USB_NO_DEVICE : packets.ready() ? USB_READY : USB_NO_ANSWER;
}

int usbLinkRead() {
  return packets.read();
}

size_t usbLinkWrite(const uint8_t *data, size_t len) {
  return connected() ? packets.write(data, len) : 0;
}

void usbLinkCounts(uint32_t &sent, uint32_t &resent) {
  sent = packets.numSent();
  resent = packets.numResent();
}

void usbLinkDropLine() {
  packets.dropLine();
}

#endif
