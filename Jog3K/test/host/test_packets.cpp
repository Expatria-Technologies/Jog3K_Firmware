// The packet protocol with the S3 bridge, over a link that loses and damages USB transfers.

#include <cstdio>
#include <cstdlib>
#include <random>
#include <string>
#include <vector>

#include "model_bridge.h"
#include "packet_link.h"

static int failures = 0;
#define CHECK(c) do { if (!(c)) { printf("%s:%d: %s\n", __func__, __LINE__, #c); failures++; } } while (0)

struct Link : PacketLink::Port {
  static const size_t SIZE = 128;  // as on the pendant
  std::string fifo, got;
  std::mt19937 random;
  double loss = 0, damage = 0;
  bool stuck = false;
  ModelBridge bridge;
  PacketLink packets{*this};
  uint32_t now = 5000;
  int drop_next = 0;

  explicit Link(unsigned seed = 1) : random(seed) { packets.restart(now); }

  size_t space() override { return SIZE - fifo.size(); }
  bool empty() override { return fifo.empty(); }
  void clear() override { fifo.clear(); }
  void write(const uint8_t *data, size_t len) override {
    CHECK(len <= space());
    fifo.append((const char *)data, len);
  }

  bool chance(double p) { return std::uniform_real_distribution<>(0, 1)(random) < p; }

  // One USB transfer, false if it is lost
  bool transfer(std::string &s) {
    if (chance(loss))
      return false;
    if (chance(damage))
      s[random() % s.size()] ^= 1 << random() % 8;
    return true;
  }

  // 1 ms with one transfer in each direction
  void step() {
    now++;
    if (!fifo.empty() && !stuck) {
      std::string s = fifo.substr(0, 64);
      fifo.erase(0, 64);
      if (drop_next)
        drop_next--;
      else if (transfer(s))
        for (const char c : s)
          bridge.from_pendant(c, now);
    }
    bridge.poll(now);
    if (!bridge.output.empty()) {
      std::string s = bridge.output.substr(0, 64);
      bridge.output.erase(0, 64);
      if (transfer(s))
        for (const char c : s)
          packets.receive(c, now);
    }
    packets.poll(now);
    for (int c; (c = packets.read()) >= 0;)
      got += (char)c;
  }

  void run(int ms) { while (ms--) step(); }
  size_t send(const std::string &s) { return packets.write((const uint8_t *)s.data(), s.size()); }
  std::string received() { std::string s; s.swap(bridge.received); return s; }
};

static void hello() {
  uint8_t p[USB_PACKET_MAX_SIZE];
  CHECK(usbPacketCrc((const uint8_t *)"123456789", 9) == 0x29B1);
  const size_t n = usbPacketBuild(p, USB_PACKET_HELLO, 0, &USB_PACKET_VERSION, 1);
  for (size_t i = 0; i < n; i++)  // older bridge firmware must not take it for a command or a session
    CHECK(p[i] != '\r' && p[i] != '\n' && p[i] != 0x87);

  Link l;
  CHECK(l.send("?") == 0);
  l.run(10);
  CHECK(l.packets.ready() && l.bridge.hellos == 1);
}

// Without an answer only Hello is sent, once a second.
static void no_answer() {
  Link l;
  l.loss = 1;
  size_t sent = 0;
  for (int i = 0; i < 5000; i++) {
    sent += l.fifo.size();
    l.step();
    CHECK(l.send("$J=X1\n") == 0);
  }
  CHECK(!l.packets.ready());
  CHECK(sent == 5 * 7 || sent == 4 * 7);
}

static void line_sent_again() {
  Link l;
  l.run(10);
  l.drop_next = 1;
  CHECK(l.send("$J=X1\n") == 6);
  l.run(10);
  CHECK(l.received() == "");
  CHECK(l.send("$J=X2\n") == 0);
  l.run(20);
  CHECK(l.received() == "$J=X1\n");
  CHECK(l.packets.numSent() == 2 && l.packets.numResent() == 1);
  l.run(200);
  CHECK(l.received() == "");
}

static void confirmation_lost() {
  Link l;
  l.run(10);
  l.send("$J=X1\n");
  l.loss = 1;       // both ways, after the line has left
  l.fifo.clear();
  l.run(1);
  l.loss = 0;
  l.run(30);
  CHECK(l.received() == "$J=X1\n");

  Link m;
  m.run(10);
  m.send("\x8B");
  for (int i = 0; i < 100; i++) {
    if (i < 50)
      m.bridge.output.clear();
    m.run(1);
  }
  m.run(50);
  CHECK(m.received() == "\x8B" && m.packets.ready());
}

static void cancel_drops_line() {
  Link l;
  l.run(10);
  l.drop_next = 1;
  l.send("$J=X1\n");
  l.run(5);
  l.packets.dropLine();
  l.send("\x85");
  CHECK(l.send("$J=X2\n") == 0);
  l.run(200);
  CHECK(l.received() == "\x85");
  CHECK(l.send("$J=X2\n") == 6);
  l.run(5);
  CHECK(l.received() == "$J=X2\n");
}

static void hold_passes_line() {
  Link l;
  l.run(10);
  l.drop_next = 1;
  l.send("$J=X1\n");
  l.run(3);
  l.send("!");
  l.run(3);
  CHECK(l.received() == "!");
  l.run(30);
  CHECK(l.received() == "$J=X1\n");

  l.drop_next = 1;  // an earlier character is lost
  l.send("?");
  l.run(3);
  l.send("!");
  l.run(25);
  CHECK(l.received() == "?!");
}

static void gives_up() {
  Link l;
  l.run(10);
  l.stuck = true;
  l.send("$J=X1\n");
  l.run(5);
  l.send("!");
  l.run(260);
  CHECK(!l.packets.ready());
  l.stuck = false;
  l.run(1100);
  CHECK(l.packets.ready() && l.received() == "");
  l.send("?");
  l.run(5);
  CHECK(l.received() == "?");
}

// Also from the middle of a line in the shell
static void junk_before_hello() {
  Link l;
  for (const char c : std::string("\xF5L\x01\x40$J=G91\x85\xF5\xF5"))
    l.bridge.from_pendant(c, l.now);
  l.run(20);
  CHECK(l.packets.ready());
}

static void text_gap() {
  Link l;
  l.run(10);
  l.bridge.from_grbl("<Idle|MPos:1.000,2");
  l.run(3);
  l.bridge.from_grbl(".000>\r\n<Idle|MPos:");
  l.bridge.output.clear();
  l.bridge.from_grbl("3.000>\r\nok\r\n");
  l.got.clear();
  l.run(5);
  CHECK(l.got == "\x18\nok\r\n");
}

// Everything arrives at most once and in order, and no line arrives after the jog cancel that dropped it.
static void random_faults() {
  int arrived = 0, lost = 0;
  for (unsigned seed = 1; seed <= 300; seed++) {
    Link l(seed);
    l.run(10);
    l.loss = 0.02 * (seed % 10);
    l.damage = 0.01 * (seed % 7);

    struct Line { int cancels_before, dropped_by; };
    std::vector<Line> lines;
    std::string chars, chars_got;
    int cancels = 0, cancels_got = 0, last = -1;

    const auto check = [&] {
      const std::string s = l.received();
      for (size_t i = 0; i < s.size(); i++) {
        if (s[i] != '$') {
          chars_got += s[i];
          cancels_got += s[i] == '\x85';
          continue;
        }
        const int n = atoi(&s[i + 4]);
        CHECK(n > last && n < (int)lines.size());
        CHECK(cancels_got >= lines[n].cancels_before);
        CHECK(!lines[n].dropped_by || cancels_got < lines[n].dropped_by);
        last = n;
        arrived++;
        i = s.find('\n', i);
        CHECK(i != std::string::npos);
      }
    };

    for (int i = 0; i < 5000 && l.packets.ready(); i++) {
      if (l.chance(0.05)) {
        char text[64];
        snprintf(text, sizeof(text), "$J=X%zu Y1234.5678 Z1234.5678 F1000.0%s\n", lines.size(),
                 l.chance(0.5) ? " G91 G21" : "");
        if (l.send(text))
          lines.push_back({ cancels, 0 });
      }
      if (l.chance(0.03)) {
        l.packets.dropLine();
        if (l.send("\x85")) {
          chars += '\x85';
          cancels++;
          for (Line &line : lines)
            if (!line.dropped_by)
              line.dropped_by = cancels;
        }
      }
      if (l.chance(0.05)) {
        const std::string c(1, "!~?\x8B\xA0"[l.random() % 5]);
        if (l.send(c))
          chars += c;
      }
      l.step();
      check();
    }
    if (l.packets.ready()) {
      l.loss = l.damage = 0;
      l.run(100);
      check();
      CHECK(chars_got == chars);
    } else {
      lost++;
      CHECK(chars.compare(0, chars_got.size(), chars_got) == 0);
    }
  }
  printf("random faults: %d lines arrived, %d of 300 connections given up\n", arrived, lost);
  CHECK(arrived > 10000);
}

int main() {
  hello(); no_answer(); line_sent_again(); confirmation_lost(); cancel_drops_line(); hold_passes_line();
  gives_up(); junk_before_hello(); text_gap(); random_faults();
  puts(failures ? "FAILED" : "packets: all passed");
  return failures != 0;
}
