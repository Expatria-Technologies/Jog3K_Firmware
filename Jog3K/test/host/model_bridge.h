#ifndef MODEL_BRIDGE_H_
#define MODEL_BRIDGE_H_

// The S3 bridge's side of the packet protocol (usb_packet.h), for tests on a PC.

#include <algorithm>
#include <string>

#include "usb_packet.h"

struct ModelBridge {
  std::string received;  // realtime characters and lines, in order, for grblHAL
  std::string output;    // packets for the pendant
  int hellos = 0;

  void from_pendant(uint8_t c, uint32_t now) {
    reader.add(c, now);
    poll(now);
  }

  void poll(uint32_t now) {
    UsbPacket p;
    while (reader.next(p, now)) {
      if (p.type == USB_PACKET_HELLO) {
        hellos++;
        numbers = {};
        number = 0;
        send(USB_PACKET_WELCOME, 0, std::string(1, (char)USB_PACKET_VERSION));
      } else if (hellos) {
        if (numbers.accept(p))
          received.append((const char *)p.data, p.len);
        text("");
      }
    }
  }

  void from_grbl(const std::string &s) {
    for (size_t i = 0; hellos && i < s.size(); i += USB_PACKET_MAX_DATA - 2)
      text(s.substr(i, USB_PACKET_MAX_DATA - 2));
  }

private:
  void text(const std::string &s) {
    number = usbPacketNext(number);
    send(USB_PACKET_TEXT, number, std::string() + (char)numbers.realtime + (char)numbers.line + s);
  }

  void send(UsbPacketType type, uint8_t n, const std::string &data) {
    uint8_t out[USB_PACKET_MAX_SIZE];
    output.append((const char *)out, usbPacketBuild(out, type, n, (const uint8_t *)data.data(), data.size()));
  }

  UsbPacketReader reader;
  UsbPacketNumbers numbers;
  uint8_t number = 0;
};

#endif
