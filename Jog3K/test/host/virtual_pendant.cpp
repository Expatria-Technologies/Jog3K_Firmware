// The pendant's message code running on a PC, for testing it against the Python simulator.
// Uses the serial port or pty given as argument, and takes button and knob actions from stdin:
//
//   press up sl1 | release up sl1 | wheel <counts> | feed <clicks> | spindle <clicks> | show | quit

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <iostream>
#include <poll.h>
#include <sstream>
#include <string>
#include <termios.h>
#include <unistd.h>

#include "controls.h"
#include "grbl_link.h"
#include "model_bridge.h"
#include "packet_link.h"
#include "usb_link.h"

static int port = -1;

static uint32_t millis() {
  using namespace std::chrono;
  static const auto t0 = steady_clock::now();
  return 1000 + duration_cast<milliseconds>(steady_clock::now() - t0).count();
}

void usbLinkBegin() {}

#if JOG3K_USB_HOST

// Packets to a model of the bridge, which is in this program and loses some of them.

static ModelBridge bridge;

class ModelPort : public PacketLink::Port {
public:
  size_t space() override { return 128; }
  bool empty() override { return true; }
  void clear() override {}
  void write(const uint8_t *data, size_t len) override {
    if (rand() % 20)
      while (len--)
        bridge.from_pendant(*data++, millis());
  }
};

static ModelPort usb;
static PacketLink packets(usb);

void usbLinkTask() {
  const uint32_t now = millis();
  static bool started = false;
  if (!started)
    packets.restart(now);
  started = true;

  char buf[256];
  const ssize_t n = packets.canReceive() ? read(port, buf, sizeof(buf)) : 0;
  if (n > 0)
    bridge.from_grbl(std::string(buf, n));
  bridge.poll(now);
  if (!bridge.received.empty()) {
    const ssize_t written = write(port, bridge.received.data(), bridge.received.size());
    if (written > 0)
      bridge.received.erase(0, written);
  }
  while (packets.canReceive() && !bridge.output.empty()) {
    packets.receive(bridge.output[0], now);
    bridge.output.erase(0, 1);
  }
  packets.poll(now);
}

usb_state_t usbLinkState() { return packets.ready() ? USB_READY : USB_NO_ANSWER; }
int usbLinkRead() { return packets.read(); }
size_t usbLinkWrite(const uint8_t *data, size_t len) { return packets.write(data, len); }
void usbLinkDropLine() { packets.dropLine(); }

void usbLinkCounts(uint32_t &sent, uint32_t &resent) {
  sent = packets.numSent();
  resent = packets.numResent();
}

#else

void usbLinkTask() {}

usb_state_t usbLinkState() {
  return port >= 0 ? USB_READY : USB_NO_DEVICE;
}

int usbLinkRead() {
  uint8_t c;
  return read(port, &c, 1) == 1 ? c : -1;
}

size_t usbLinkWrite(const uint8_t *data, size_t len) {
  // Accept a few bytes at a time to exercise partial writes.
  const ssize_t n = write(port, data, len > 7 ? 7 : len);
  return n > 0 ? n : 0;
}

void usbLinkDropLine() {}
void usbLinkCounts(uint32_t &sent, uint32_t &resent) { sent = resent = 0; }

#endif

static int buttonNumber(const std::string &name) {
  static const char *const names[NUM_BUTTONS] = { "halt", "hold", "start", "spindle", "mist", "flood", "home",
    "spindlereset", "feedreset", "up", "down", "left", "right", "raise", "lower", "sl1", "sl2" };
  for (int i = 0; i < NUM_BUTTONS; i++)
    if (name == names[i])
      return i;
  std::cerr << "unknown button " << name << "\n";
  exit(2);
}

static void show() {
  machine_status_t s = grblLink.status();
  extern Controls controls;
  controls.describe(s);
  printf("{\"state\": %d, \"substate\": %d, \"control\": %s, \"homed\": %s, \"axis\": %d, \"mode\": %d, "
         "\"modifier\": %d, \"stepsize\": %g, \"feed_over\": %d, \"rapid_over\": %d, \"spindle_over\": %d, "
         "\"rpm\": %d, \"wcs\": %d, \"x\": %.3f, \"y\": %.3f, \"z\": %.3f, \"message\": \"%s\"}\n",
         s.machine_state, s.machine_substate, s.mpg_control ? "true" : "false", s.homed ? "true" : "false", s.jog_axis,
         s.jog_mode.mode, s.jog_mode.modifier, s.jog_stepsize, s.feed_override, s.rapid_override, s.spindle_override,
         s.spindle_rpm, s.current_wcs, s.coordinate.x, s.coordinate.y, s.coordinate.z, s.message);
  fflush(stdout);
}

Controls controls(grblLink);

int main(int argc, char **argv) {
  if (argc != 2 || (port = open(argv[1], O_RDWR | O_NOCTTY | O_NONBLOCK)) < 0) {
    std::cerr << "usage: virtual_pendant <port>\n";
    return 2;
  }
  termios tio;
  tcgetattr(port, &tio);
  cfmakeraw(&tio);
  tcsetattr(port, TCSANOW, &tio);

  grblLink.begin();

  PendantInput in = {};
  uint32_t last_tick = millis();
  std::string pending;

  for (;;) {
    pollfd fds[] = { { 0, POLLIN, 0 }, { port, POLLIN, 0 } };
    poll(fds, 2, 1);

    if (fds[0].revents) {
      char buf[256];
      const ssize_t n = read(0, buf, sizeof(buf));
      if (n <= 0)
        return 0;
      pending.append(buf, n);
    }

    grblLink.poll(millis());

    const uint32_t now = millis();
    if (now - last_tick >= 10) {
      last_tick = now;
      in.wheel_counts = in.feed_clicks = in.spindle_clicks = 0;
      const size_t eol = pending.find('\n');
      if (eol != std::string::npos) {
        std::istringstream words(pending.substr(0, eol));
        pending.erase(0, eol + 1);
        std::string action, arg;
        words >> action;
        while (words >> arg) {
          if (action == "press")
            in.buttons |= 1u << buttonNumber(arg);
          else if (action == "release")
            in.buttons &= ~(1u << buttonNumber(arg));
          else if (action == "wheel")
            in.wheel_counts = std::stoi(arg);
          else if (action == "feed")
            in.feed_clicks = std::stoi(arg);
          else if (action == "spindle")
            in.spindle_clicks = std::stoi(arg);
        }
        if (action == "show")
          show();
        else if (action == "quit")
          return 0;
      }
      if (const uint8_t code = grblLink.takeError())
        controls.onError(code);
      controls.poll(now, in, grblLink.status());
    }
  }
}
