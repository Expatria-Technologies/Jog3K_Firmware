#ifndef PACKET_LINK_H_
#define PACKET_LINK_H_

#include <stddef.h>
#include <stdint.h>

#include "usb_packet.h"

/**
 * The pendant's side of the packet protocol with the S3 bridge, see usb_packet.h. Independent of the
 * hardware, usb_link_host.cpp connects it to USB.
 *
 * At most one packet with real-time characters and one with a line wait for confirmation. They have
 * their own numbers, so a real-time character never waits for a line.
 */
class PacketLink {
public:
  static const uint32_t RESEND_MS = 20;    // a packet without confirmation is sent again
  static const uint32_t GIVE_UP_MS = 250;  // the connection is lost after this long without one
  static const uint32_t HELLO_MS = 1000;

  class Port {
  public:
    /// Number of bytes that can be written now.
    virtual size_t space() = 0;
    /// True if all bytes written have left the buffer.
    virtual bool empty() = 0;
    virtual void write(const uint8_t *data, size_t len) = 0;
    /// Drops what is still in the buffer.
    virtual void clear() = 0;
  };

  explicit PacketLink(Port &port) : port(port) {}

  /// Starts again with Hello, for use when USB has been connected.
  void restart(uint32_t now_ms);

  void receive(uint8_t c, uint32_t now_ms);

  /// Call continuously, sends what is due.
  void poll(uint32_t now_ms);

  /// True if the bridge has answered.
  bool ready() const { return welcomed; }

  /// Packets sent since power-up, and how many of those were sent again.
  uint32_t numSent() const { return sent; }
  uint32_t numResent() const { return resent; }

  /// True if the text of another packet can be received.
  bool canReceive() const { return rx_count + USB_PACKET_MAX_DATA < sizeof(rx); }

  /// Returns the next character from grblHAL or -1.
  int read();

  /// Takes either a complete line with its newline or real-time characters. Returns len, or 0 if
  /// it has to wait.
  size_t write(const uint8_t *data, size_t len);

  /// Never sends the unconfirmed line again.
  void dropLine() { line.size = 0; }

private:
  struct Outgoing {
    uint8_t packet[USB_PACKET_MAX_SIZE];
    size_t size = 0;  // 0 when nothing waits for confirmation
    uint8_t number = 0;
    bool sent;
    uint32_t start_ms, sent_ms;
  };

  void queue(Outgoing &out, UsbPacketType type, const uint8_t *data, size_t len);
  void send(Outgoing &out);
  void handle(const UsbPacket &p);
  void confirm(Outgoing &out, uint8_t number);
  void put(uint8_t c);

  Port &port;
  uint32_t now = 0;
  bool welcomed = false;
  uint32_t hello_ms = 0;
  uint32_t sent = 0, resent = 0;

  Outgoing realtime, line;
  uint8_t waiting[USB_PACKET_MAX_DATA];  // real-time characters for the next packet
  size_t num_waiting = 0;

  UsbPacketReader reader;
  uint8_t rx[512];
  size_t rx_tail = 0, rx_count = 0;
  uint8_t last_text = 0;
  bool skip_line = false;  // part of this line is missing
};

#endif
