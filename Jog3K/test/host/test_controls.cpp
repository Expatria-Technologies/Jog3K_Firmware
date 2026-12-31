// Checks which messages the buttons, knobs and jog selections produce.

#include <cstdio>
#include <functional>
#include <string>
#include <vector>

#include "controls.h"
#include "tx_queue.h"

static int failures = 0;

#define CHECK(cond) do { if (!(cond)) { failures++; printf("%s:%d: failed: %s\n", __func__, __LINE__, #cond); } } while (0)

struct Port : GrblPort {
  std::vector<std::string> sent;
  bool realtime(uint8_t c) override {
    char buf[8];
    snprintf(buf, sizeof(buf), "0x%02X", c);
    sent.push_back(buf);
    return true;
  }
  bool line(const char *text) override { sent.push_back(text); return true; }
  void purgeLines() override {}
};

struct Bench {
  Port port;
  Controls controls{port};
  machine_status_t status = {};
  PendantInput in = {};
  uint32_t now = 1000;

  explicit Bench(machine_state_t state = STATE_IDLE, bool control = true) {
    run(10);  // not connected yet
    status.machine_state = state;
    status.mpg_control = control;
    status.feed_override = status.rapid_override = status.spindle_override = 100;
    run(20);
  }
  void tick() {
    now += 10;
    if (now % 100 == 0)
      status.reports++;
    controls.poll(now, in, status);
    in.wheel_counts = in.feed_clicks = in.spindle_clicks = 0;
  }
  void run(uint32_t ms) { for (uint32_t t = 0; t < ms; t += 10) tick(); }
  void down(Button b) { in.buttons |= 1u << b; tick(); }
  void up(Button b) { in.buttons &= ~(1u << b); tick(); }
  void press(Button b) { down(b); up(b); }
  std::vector<std::string> take() { auto s = port.sent; port.sent.clear(); return s; }
  machine_status_t display() { machine_status_t s = status; controls.describe(s); return s; }
};

using Sent = std::vector<std::string>;

static void test_plain_buttons() {
  const struct { Button b; Sent sent; } table[] = {
    { BTN_HALT, { "0x18" } },          { BTN_HOLD, { "0x21" } },      { BTN_CYCLE_START, { "0x7E" } },
    { BTN_SPINDLE, { "M3 S1000" } },   { BTN_MIST, { "0xA1" } },      { BTN_FLOOD, { "0xA0" } },
    { BTN_HOME, { "$H" } },            { BTN_SPINDLE_RESET, { "0x99" } }, { BTN_FEED_RESET, { "0x90" } },
  };
  for (const auto &t : table) {
    Bench b;
    b.press(t.b);
    CHECK(b.take() == t.sent);
    b.run(200);
    CHECK(b.take().empty());
  }
}

static void test_shifted_buttons() {
  const struct { Button b; Sent sent; } table[] = {
    { BTN_UP, { "G65 P3000" } },    { BTN_DOWN, { "G65 P3001" } },  { BTN_LEFT, { "G65 P3002" } },
    { BTN_RIGHT, { "G65 P3003" } }, { BTN_RAISE, { "G65 P3004" } }, { BTN_LOWER, { "G65 P3005" } },
    { BTN_HOME, { "G65 P3006" } },  { BTN_HALT, { "0x18" } },
    { BTN_HOLD, {} },          { BTN_CYCLE_START, {} },   { BTN_SPINDLE, {} },      { BTN_MIST, {} },
    { BTN_FLOOD, {} },         { BTN_FEED_RESET, {} },    { BTN_SPINDLE_RESET, {} },
  };
  for (const Button sl : { BTN_SL1, BTN_SL2 })
    for (const auto &t : table) {
      Bench b;
      b.down(sl);
      b.press(t.b);
      CHECK(b.take() == t.sent);
      // Letting go of SL first must not turn the button into its plain function
      b.down(t.b);
      b.take();
      b.up(sl);
      b.run(300);
      CHECK(b.take().empty());
    }
}

static void test_act_on_press_or_release() {
  for (const Button btn : { BTN_HALT, BTN_HOLD, BTN_CYCLE_START }) {
    Bench b;
    b.down(btn);
    CHECK(b.take().size() == 1);
    b.up(btn);
    CHECK(b.take().empty());
  }
  Bench b;
  b.down(BTN_FLOOD);
  CHECK(b.take().empty());
  b.up(BTN_FLOOD);
  CHECK(b.take() == Sent{ "0xA0" });
}

static void test_unlock() {
  Bench b(STATE_ALARM);
  b.press(BTN_CYCLE_START);
  CHECK(b.take() == Sent{ "0x7E" });
  b.down(BTN_SL1);
  b.press(BTN_CYCLE_START);
  CHECK(b.take() == Sent{ "$X" });

  Bench no_control(STATE_ALARM, false);
  no_control.down(BTN_SL2);
  no_control.press(BTN_CYCLE_START);
  CHECK(no_control.take().empty());
}

static void test_without_control() {
  Bench b(STATE_IDLE, false);
  for (const Button btn : { BTN_SPINDLE, BTN_HOME, BTN_UP, BTN_RAISE })
    b.press(btn);
  b.in.wheel_counts = 40;
  b.run(200);
  CHECK(b.take().empty());
  CHECK(std::string(b.display().message) == "Press SL1+SL2 first");
  for (const Button btn : { BTN_HALT, BTN_HOLD, BTN_CYCLE_START, BTN_FLOOD, BTN_MIST })
    b.press(btn);
  CHECK((b.take() == Sent{ "0x18", "0x21", "0x7E", "0xA0", "0xA1" }));
}

static void test_spindle_stop_in_hold() {
  for (const bool control : { true, false }) {
    Bench b(STATE_HOLD, control);
    b.status.spindle_on = true;
    b.press(BTN_SPINDLE);
    CHECK(b.take() == Sent{ "0x9E" });
    b.status.spindle_on = false;
    b.press(BTN_SPINDLE);
    CHECK(b.take() == Sent{ "0x9E" });
  }
}

static void test_no_lines_while_running() {
  Bench b(STATE_CYCLE);
  b.press(BTN_HOME);
  b.press(BTN_SPINDLE);
  b.down(BTN_UP);
  b.in.wheel_counts = 40;
  b.run(200);
  CHECK(b.take().empty());
}

static void test_take_control() {
  Bench b(STATE_IDLE, false);
  b.down(BTN_SL1);
  b.run(50);
  CHECK(b.take().empty());
  b.down(BTN_SL2);
  CHECK(b.take() == Sent{ "0x8B" });
  b.status.mpg_control = true;
  b.in.wheel_counts = 40;  // ignored until both are released
  b.run(500);
  CHECK(b.take().empty());
  CHECK(b.display().jog_axis == 0);
  b.up(BTN_SL1);
  b.run(50);
  b.down(BTN_SL1);  // SL2 is still down, does not count as a new press
  CHECK(b.take().empty());
  b.up(BTN_SL1);
  b.up(BTN_SL2);
  b.down(BTN_SL2);
  b.down(BTN_SL1);
  CHECK(b.take() == Sent{ "0x8B" });
}

static void test_control_refused() {
  Bench busy(STATE_CYCLE, false);
  busy.in.buttons = 1u << BTN_SL1 | 1u << BTN_SL2;
  busy.run(1500);
  CHECK(busy.take().empty());

  Bench b(STATE_IDLE, false);  // the controller does not grant it
  b.in.buttons = 1u << BTN_SL1 | 1u << BTN_SL2;
  b.run(1200);
  CHECK((b.take() == Sent{ "0x8B", "0x87" }));
  CHECK(std::string(b.display().message) == "Control refused");
}

static void test_tool_change() {
  Bench b(STATE_TOOL_CHANGE, false);
  b.run(300);
  b.press(BTN_RIGHT);  // not without control
  b.in.wheel_counts = 8;
  b.run(500);
  CHECK(b.take().empty());

  b.in.buttons = 1u << BTN_SL1 | 1u << BTN_SL2;
  b.tick();
  CHECK(b.take() == Sent{ "0x8B" });
  b.status.mpg_control = true;
  b.in.buttons = 0;
  b.run(300);
  CHECK(b.take().empty());

  b.in.wheel_counts = 4;
  b.tick();
  Sent sent = b.take();
  CHECK(sent.size() == 1 && sent[0].rfind("$J=", 0) == 0);
  b.status.machine_state = STATE_JOG;
  b.run(200);
  CHECK(b.take() == Sent{ "0x85" });
  b.status.machine_state = STATE_TOOL_CHANGE;

  b.press(BTN_SPINDLE);  // jogging only
  CHECK(b.take().empty());

  // grblHAL turns these on before it returns to the work
  for (bool machine_status_t::*on : { &machine_status_t::spindle_on, &machine_status_t::flood, &machine_status_t::mist }) {
    b.status.*on = true;
    CHECK(!canJog(b.status));
    b.in.wheel_counts = 8;
    b.down(BTN_RIGHT);
    b.up(BTN_RIGHT);
    b.run(300);
    CHECK(b.take().empty());
    b.status.*on = false;
  }

  b.run(31000);  // released without input here too
  CHECK(b.take()[0] == "0x8B");
}

static void test_control_timeout() {
  Bench b;
  b.run(29000);
  CHECK(b.take().empty());
  b.in.feed_clicks = 1;  // any use starts the 30 s again
  b.tick();
  CHECK(b.take() == Sent{ "0x93" });
  b.run(29900);
  CHECK(b.take().empty());
  b.status.machine_state = STATE_CYCLE;  // waits for motion to finish
  b.run(5000);
  CHECK(b.take().empty());
  b.status.machine_state = STATE_IDLE;  // and only counts from there, a macro may go on after a dwell
  b.run(29900);
  CHECK(b.take().empty());
  b.run(200);
  CHECK(b.take() == Sent{ "0x8B" });
  b.status.mpg_control = false;
  b.run(40000);
  CHECK(b.take().empty());
}

static void test_knobs() {
  Bench b;
  b.in.feed_clicks = 2;
  b.in.spindle_clicks = -1;
  b.tick();
  CHECK((b.take() == Sent{ "0x93", "0x93", "0x9D" }));

  b.down(BTN_SL1);
  b.in.wheel_counts = 4;
  b.in.feed_clicks = 2;
  b.in.spindle_clicks = -1;
  b.tick();
  CHECK(b.take().empty());
  CHECK(b.display().jog_axis == 1);
  CHECK(b.display().jog_mode.mode == JOGMODE_STEP && b.display().jog_mode.modifier == 3);
  b.in.wheel_counts = -8;
  b.in.feed_clicks = 1;
  b.in.spindle_clicks = 1;
  b.tick();
  CHECK(b.display().jog_axis == 2);
  CHECK(b.display().jog_mode.mode == JOGMODE_FAST && b.display().jog_mode.modifier == 0);
  b.up(BTN_SL1);

  b.down(BTN_SL2);
  b.in.feed_clicks = -1;
  b.tick();
  b.in.feed_clicks = -1;
  b.tick();
  b.in.feed_clicks = -1;  // already at the lowest level
  b.tick();
  b.in.feed_clicks = 2;
  b.tick();
  CHECK((b.take() == Sent{ "0x96", "0x97", "0x95" }));
  b.in.wheel_counts = 8;
  b.in.spindle_clicks = 1;
  b.tick();
  CHECK(b.display().spindle_rpm == 1100);
  CHECK(b.display().jog_stepsize == 15200);
  CHECK(b.take().empty());
  b.up(BTN_SL2);
  b.press(BTN_SPINDLE);
  CHECK(b.take() == Sent{ "M3 S1100" });
}

static void test_running_spindle() {
  Bench b;
  b.status.spindle_on = true;
  b.down(BTN_SL2);
  for (int i = 0; i < 40; i++) {
    b.in.spindle_clicks = 1;
    b.tick();
  }
  b.run(300);
  const Sent sent = b.take();
  CHECK(sent.size() >= 2 && sent.size() <= 4);
  CHECK(!sent.empty() && sent.back() == "S5000");
  b.up(BTN_SL2);
  b.press(BTN_SPINDLE);
  CHECK(b.take() == Sent{ "M5" });
  b.status.machine_state = STATE_HOLD;
  b.press(BTN_SPINDLE);
  CHECK(b.take() == Sent{ "0x9E" });
}


static void test_arrow_step() {
  Bench b;
  b.down(BTN_SL1);
  b.in.feed_clicks = 2;
  b.in.spindle_clicks = 1;
  b.tick();
  b.up(BTN_SL1);
  b.down(BTN_LEFT);
  b.run(1000);
  b.up(BTN_LEFT);
  CHECK(b.take() == Sent{ "$J=G91 G21 X-0.1000 F1000.0" });
}

static void test_arrow_continuous() {
  Bench b;
  b.down(BTN_UP);
  Sent sent = b.take();  // half a second at 15000 mm/min
  CHECK(sent.size() == 5 && sent[0] == "$J=G91 G21 Y25.0000 F15000.0");
  b.status.machine_state = STATE_JOG;
  b.run(2000);
  CHECK(b.take().empty());  // not extended without movement in the reports
  b.status.coordinate.y = 50;
  b.tick();
  CHECK(b.take().size() == 2);
  b.up(BTN_UP);
  CHECK(b.take() == Sent{ "0x85" });

  // Pressed again at once: waits until the first jog has come to rest
  b.down(BTN_UP);
  b.run(500);
  CHECK(b.take().empty());
  b.status.machine_state = STATE_IDLE;
  b.tick();
  CHECK(b.take().size() == 5);

  // Losing permission cancels, and the held button does not start again
  b.status.machine_state = STATE_ALARM;
  b.tick();
  CHECK(b.take() == Sent{ "0x85" });
  b.status.machine_state = STATE_IDLE;
  b.run(500);
  CHECK(b.take().empty());
}

static void test_arrow_combinations() {
  Bench b;
  b.in.buttons = 1u << BTN_RIGHT | 1u << BTN_DOWN;
  b.tick();
  Sent sent = b.take();
  CHECK(!sent.empty() && sent[0] == "$J=G91 G21 X17.6777 Y-17.6777 F15000.0");
  b.in.buttons |= 1u << BTN_LEFT;  // opposite directions cancel out, only Y remains
  b.tick();
  CHECK(b.take() == Sent{ "0x85" });
  b.run(400);
  sent = b.take();
  CHECK(!sent.empty() && sent[0] == "$J=G91 G21 Y-25.0000 F15000.0");
}

static void test_arrow_error() {
  Bench b;
  b.down(BTN_RAISE);
  b.take();
  b.controls.onError(15);
  CHECK(b.take() == Sent{ "0x85" });
  b.run(1000);
  CHECK(b.take().empty());
  CHECK(b.display().message[0] == '\0' || std::string(b.display().message) == "Error 15");
}

static void test_wheel() {
  Bench b;
  b.down(BTN_SL1);
  b.in.feed_clicks = 2;
  b.in.spindle_clicks = 1;
  b.tick();
  b.up(BTN_SL1);
  b.in.wheel_counts = 4;
  b.run(50);
  CHECK(b.take() == Sent{ "$J=G91 G21 X0.1000 F1000.0" });
  b.run(100);
  CHECK(b.take() == Sent{ "0x85" });

  // Pressing an arrow while the wheel jogs stops the wheel first
  b.in.wheel_counts = 4;
  b.run(30);
  b.take();
  b.down(BTN_UP);
  CHECK(b.take() == Sent{ "0x85" });
  b.run(300);
  CHECK(b.take() == Sent{ "$J=G91 G21 Y0.1000 F1000.0" });
}

// The speed on the display limits the wheel in fast and slow, the step size is separate.
static void test_wheel_modes() {
  Bench b;
  b.in.wheel_counts = 4;  // one click in 10 ms, faster than the reference speed
  b.tick();
  CHECK(b.take() == Sent{ "$J=G91 G21 X1.0000 F1000.0" });  // the first click, speed still unknown
  b.run(300);
  b.take();

  b.down(BTN_SL1);
  b.in.feed_clicks = 1;
  b.tick();
  CHECK(std::string(b.display().message) == "Wheel 1.000 mm/click");
  b.in.spindle_clicks = 1;
  b.tick();
  CHECK(std::string(b.display().message) == "Wheel 0.100 mm/click");
  CHECK(b.display().jog_stepsize == 150);
  b.up(BTN_SL1);
  b.in.wheel_counts = 4;  // was not turned with SL1 held, jogs at once
  b.tick();
  CHECK(b.take() == Sent{ "$J=G91 G21 X0.1000 F100.0" });
  b.run(200);
  b.take();

  b.down(BTN_SL2);
  b.in.wheel_counts = 4;
  b.tick();
  CHECK(b.display().jog_stepsize == 160);

  // Still turning when SL2 is released: no jog until the wheel has rested
  b.up(BTN_SL2);
  for (int i = 0; i < 50; i++) {
    b.in.wheel_counts = 4;
    b.tick();
  }
  b.run(200);
  b.in.wheel_counts = 4;
  b.tick();
  CHECK(b.take().empty());
  CHECK(b.display().jog_stepsize == 160);
  b.run(250);
  b.in.wheel_counts = -4;
  b.tick();
  CHECK(b.take() == Sent{ "$J=G91 G21 X-0.1000 F100.0" });
}

static void test_halt() {
  Bench b;
  b.down(BTN_UP);
  b.take();
  b.down(BTN_HALT);
  b.run(500);
  CHECK(b.take() == Sent{ "0x18" });  // no jog cancel after it, and the held arrow stays off

  Bench both;  // also while SL1 and SL2 are held
  both.in.buttons = 1u << BTN_SL1 | 1u << BTN_SL2;
  both.tick();
  both.take();
  both.down(BTN_HALT);
  CHECK(both.take() == Sent{ "0x18" });
}

static void test_link_loss() {
  Bench b;
  b.down(BTN_UP);
  b.down(BTN_FLOOD);
  b.take();
  b.status.machine_state = STATE_DISCONNECTED;
  b.status.mpg_control = false;
  b.run(200);
  b.press(BTN_HOLD);
  b.in.wheel_counts = 40;
  b.in.feed_clicks = 5;
  b.run(200);
  b.status.machine_state = STATE_IDLE;
  b.status.mpg_control = true;
  b.run(500);
  CHECK(b.take().empty());  // nothing is remembered from while the link was down
}

static std::string written;
static size_t room;

static size_t limitedWrite(const uint8_t *data, size_t len) {
  if (len > room)
    len = room;
  written.append((const char *)data, len);
  room -= len;
  return len;
}

// The firmware has no %f, so it formats numbers itself. The result has to be the same.
static void test_jog_format() {
  const float values[] = { 0, 0.0001f, 0.00004f, 0.03125f, 0.09996f, 0.99996f, 1, 9.99995f, 100.1f, 1234.5678f, 15000 };
  for (float v : values)
    for (float distance : { v, -v }) {
      if (distance < 0 && v < 0.00005f)
        continue;
      const JogMove move = { 'X', distance };
      char line[64], expected[64];
      const size_t len = formatJog(line, sizeof(line), &move, 1, v);
      snprintf(expected, sizeof(expected), "$J=G91 G21 X%.4f F%.1f", distance == 0 ? 0.0 : distance, v);
      CHECK(std::string(line) == expected);
      CHECK(len == std::string(line).size());
    }
}

static void test_announcement() {
  Bench b;
  b.controls.announce("Crash: hang");
  b.run(5000);
  CHECK(std::string(b.display().message) == "Crash: hang");
  b.press(BTN_FLOOD);
  b.run(50);
  CHECK(b.display().message[0] == '\0');
}

static void test_tx_queue() {
  TxQueue tx;
  tx.line("$J=one");
  tx.line("$J=two");
  room = 4;
  tx.pump(limitedWrite);
  tx.realtime(0x85);
  tx.purgeLines();
  tx.line("M5");
  room = 100;
  tx.pump(limitedWrite);
  // The byte overtakes, the started line is completed and the other one is gone
  CHECK(written == "$J=o\x85ne\nM5\n");
  CHECK(tx.empty());

  for (size_t i = 0; i < TxQueue::NUM_LINES; i++)
    CHECK(tx.line("x"));
  CHECK(!tx.line("x"));
  tx.clear();
  CHECK(!tx.line(std::string(TxQueue::MAX_LINE - 1, 'x').c_str()));
  CHECK(tx.line(std::string(TxQueue::MAX_LINE - 2, 'x').c_str()));
}

static void test_tx_unanswered() {
  TxQueue tx;
  std::string sent;
  for (int i = 0; i < TxQueue::MAX_UNANSWERED; i++) {
    tx.line("a");
    sent += "a\n";
  }
  tx.line("b");
  tx.line("c");
  written.clear();
  room = 1000;
  tx.pump(limitedWrite);
  CHECK(written == sent);

  // Each answer lets one more line go
  tx.answered();
  tx.pump(limitedWrite);
  CHECK(written == sent + "b\n");

  // A cancel is not held back, drops what waits here and starts a new count
  tx.purgeLines();
  tx.realtime(0x85);
  tx.line("d");
  tx.pump(limitedWrite);
  CHECK(written == sent + "b\n\x85" "d\n");
  CHECK(tx.numUnanswered() == 1);

  // Late answers to dropped lines do no harm
  for (int i = 0; i < 20; i++)
    tx.answered();
  CHECK(tx.numUnanswered() == 0);
}

int main() {
  test_plain_buttons();
  test_shifted_buttons();
  test_act_on_press_or_release();
  test_unlock();
  test_without_control();
  test_spindle_stop_in_hold();
  test_no_lines_while_running();
  test_take_control();
  test_control_refused();
  test_tool_change();
  test_control_timeout();
  test_knobs();
  test_running_spindle();
  test_arrow_step();
  test_arrow_continuous();
  test_arrow_combinations();
  test_arrow_error();
  test_wheel();
  test_wheel_modes();
  test_halt();
  test_link_loss();
  test_jog_format();
  test_announcement();
  test_tx_queue();
  test_tx_unanswered();
  printf("%s\n", failures ? "FAILED" : "all control tests passed");
  return failures != 0;
}
