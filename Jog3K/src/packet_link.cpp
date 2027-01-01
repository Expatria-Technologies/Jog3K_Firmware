#include <string.h>

#include "packet_link.h"

static const uint8_t CAN = 0x18;  // the parser drops the line it has received in part

void PacketLink::restart(uint32_t now_ms) {
  welcomed = false;
  hello_ms = now_ms - HELLO_MS;
  realtime.size = line.size = num_waiting = 0;
  realtime.number = line.number = 0;
  port.clear();
}

void PacketLink::queue(Outgoing &out, UsbPacketType type, const uint8_t *data, size_t len) {
  out.number = usbPacketNext(out.number);
  out.size = usbPacketBuild(out.packet, type, out.number, data, len);
  out.sent = false;
  out.start_ms = now;
}

void PacketLink::send(Outgoing &out) {
  // A repeat waits until the last copy has left, otherwise copies would pile up in front of a jog cancel.
  if (out.sent ? now - out.sent_ms < RESEND_MS || !port.empty() : port.space() < out.size)
    return;
  port.write(out.packet, out.size);
  sent++;
  if (out.sent)
    resent++;
  out.sent = true;
  out.sent_ms = now;
}

void PacketLink::poll(uint32_t now_ms) {
  UsbPacket p;

  now = now_ms;
  while (reader.next(p, now))
    handle(p);

  if (!welcomed) {
    if (now - hello_ms >= HELLO_MS && port.empty()) {
      uint8_t hello[USB_PACKET_MAX_SIZE];
      hello_ms = now;
      port.write(hello, usbPacketBuild(hello, USB_PACKET_HELLO, 0, &USB_PACKET_VERSION, 1));
    }
    return;
  }

  if ((realtime.size && now - realtime.start_ms >= GIVE_UP_MS) || (line.size && now - line.start_ms >= GIVE_UP_MS)) {
    restart(now);
    return;
  }

  if (!realtime.size && num_waiting) {
    queue(realtime, USB_PACKET_REALTIME, waiting, num_waiting);
    num_waiting = 0;
  }

  if (realtime.size)
    send(realtime);
  else if (line.size)
    send(line);
}

size_t PacketLink::write(const uint8_t *data, size_t len) {
  if (!welcomed || !len)
    return 0;

  if (data[len - 1] != '\n') {
    if (num_waiting + len > sizeof(waiting))
      return 0;
    memcpy(waiting + num_waiting, data, len);
    num_waiting += len;
    return len;
  }

  // A line must not arrive before the real-time characters that came first, such as a jog cancel.
  if (line.size || realtime.size || num_waiting || len > USB_PACKET_MAX_DATA)
    return 0;
  queue(line, USB_PACKET_LINE, data, len);
  return len;
}

void PacketLink::receive(uint8_t c, uint32_t now_ms) {
  UsbPacket p;

  now = now_ms;
  reader.add(c, now);
  while (reader.next(p, now))
    handle(p);
}

void PacketLink::confirm(Outgoing &out, uint8_t number) {
  if (out.size && out.sent && number == out.number)
    out.size = 0;
}

void PacketLink::handle(const UsbPacket &p) {
  if (p.type == USB_PACKET_WELCOME && p.len == 1 && p.data[0] == USB_PACKET_VERSION) {
    welcomed = true;
    last_text = 0;
    skip_line = false;
    put(CAN);
    put('\n');
  } else if (p.type == USB_PACKET_TEXT && p.len >= 2 && welcomed) {
    confirm(realtime, p.data[0]);
    confirm(line, p.data[1]);

    if (p.number == last_text)
      return;
    if (p.number != usbPacketNext(last_text)) {
      put(CAN);
      skip_line = true;
    }
    last_text = p.number;

    for (size_t i = 2; i < p.len; i++) {
      if (p.data[i] == '\n')
        skip_line = false;
      if (!skip_line)
        put(p.data[i]);
    }
  }
}

void PacketLink::put(uint8_t c) {
  if (rx_count < sizeof(rx))
    rx[(rx_tail + rx_count++) % sizeof(rx)] = c;
}

int PacketLink::read() {
  if (!rx_count)
    return -1;
  const uint8_t c = rx[rx_tail];
  rx_tail = (rx_tail + 1) % sizeof(rx);
  rx_count--;
  return c;
}
