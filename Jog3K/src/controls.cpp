#include <math.h>
#include <stdio.h>
#include <string.h>

#include "controls.h"

namespace {

const uint32_t CONTROL_REPLY_MS = 1000;
const uint32_t MESSAGE_MS = 2500;
const uint32_t RPM_INTERVAL_MS = 200;
const uint32_t RAPID_SETTLE_MS = 500;  // time for a report to show the rapid override just sent
const uint32_t WHEEL_REST_MS = 250;    // the wheel has to rest this long after a selection before it jogs
const int32_t RPM_PER_CLICK = 100;
const int32_t MAX_RPM = 60000;

// SL2 with the wheel, for each jog mode
const float JOG_BASE_STEP[NUM_JOGMODES] = { 100, 100, 1 };
const float JOG_BASE_MIN[NUM_JOGMODES] = { 100, 100, 1 };
const float JOG_BASE_MAX[NUM_JOGMODES] = { 30000, 30000, 10 };

constexpr uint32_t bit(Button b) { return 1u << b; }

const uint32_t SELECT_BUTTONS = bit(BTN_SL1) | bit(BTN_SL2);

// Selected with SL1 or SL2 held. Added to FIRST_MACRO for the number of the macro file.
int8_t macroFor(Button b) {
  switch (b) {
    case BTN_UP: return 0;
    case BTN_DOWN: return 1;
    case BTN_LEFT: return 2;
    case BTN_RIGHT: return 3;
    case BTN_RAISE: return 4;
    case BTN_LOWER: return 5;
    case BTN_HOME: return 6;
    default: return -1;
  }
}

int32_t wrap(int32_t value, int32_t count) {
  value %= count;
  return value < 0 ? value + count : value;
}

template <typename T> T limit(T value, T low, T high) {
  return value < low ? low : value > high ? high : value;
}

bool moving(const machine_status_t &status) {
  switch (status.machine_state) {
    case STATE_CYCLE:
    case STATE_HOLD:
    case STATE_HOMING:
    case STATE_JOG:
      return true;
    default:
      return false;
  }
}

}

void Controls::show(const char *text) {
  snprintf(message, sizeof(message), "%s", text);
  message_ms = now;
  message_stays = false;
}

void Controls::announce(const char *text) {
  show(text);
  message_stays = true;
}

void Controls::jog(char axis, float distance, float feed) {
  char line[64];
  const JogMove move[] = { { axis, distance } };
  formatJog(line, sizeof(line), move, 1, feed);
  port.line(line);
}

void Controls::cancel() {
  port.purgeLines();
  port.realtime(RT_JOG_CANCEL);
}

void Controls::stopJogs(const machine_status_t &status) {
  if (wheel.active()) {
    wheel.stop();
    arrows.waitForIdle(status);
  }
  arrows.poll({}, status, false);
}

/// Lines and macros are only sent with control, and never into a running job.
bool Controls::mayCommand(const machine_status_t &status, bool in_alarm) {
  if (!status.mpg_control) {
    show("Press SL1+SL2 first");
    return false;
  }
  if (status.machine_state == STATE_IDLE || (in_alarm && status.machine_state == STATE_ALARM))
    return true;
  show(status.machine_state == STATE_ALARM ? "Unlock first" : "Machine is busy");
  return false;
}

void Controls::sendControlToggle(const machine_status_t &status) {
  port.realtime(RT_MPG_TOGGLE);
  control_pending = true;
  control_before = status.mpg_control;
  control_report_asked = false;
  control_sent_ms = now;
}

void Controls::toggleControl(const machine_status_t &status) {
  if (control_pending)
    return;

  if (status.mpg_control) {
    stopJogs(status);
    sendControlToggle(status);
  } else if (status.machine_state == STATE_IDLE || status.machine_state == STATE_ALARM)
    sendControlToggle(status);
  else
    show("Control refused: busy");
}

void Controls::pollControl(const PendantInput &in, const machine_status_t &status) {
  if ((in.buttons & SELECT_BUTTONS) == SELECT_BUTTONS && !chord) {
    chord = true;
    toggleControl(status);
  } else if (!(in.buttons & SELECT_BUTTONS))
    chord = false;

  // Motion counts as use: a macro can be idle for a moment between two moves, and grblHAL would drop
  // the rest of it if control were released there.
  if (in.buttons || in.wheel_counts || in.feed_clicks || in.spindle_clicks || moving(status))
    last_input_ms = now;

  // 0x8B is a toggle, so nothing is sent again until its result is known. grblHAL reports |MPG:
  // when it changes. A full report is asked for as well, in case that one was lost.
  if (control_pending) {
    const uint32_t waited = now - control_sent_ms;
    if (status.mpg_control != control_before) {
      control_pending = false;
      last_input_ms = now;
      show("");  // the display already shows who has control
    } else if (waited >= CONTROL_REPLY_MS) {
      control_pending = false;
      last_input_ms = now;
      show(status.mpg_control ? "Still in control" : "Control refused");
    } else if (waited >= CONTROL_REPLY_MS / 4 && !control_report_asked) {
      control_report_asked = true;
      port.realtime(RT_STATUS_ALL);
    }
  } else if (status.mpg_control && now - last_input_ms >= CONTROL_TIMEOUT_MS) {
    stopJogs(status);
    sendControlToggle(status);
  }
}

void Controls::onPress(Button b, bool shifted, const machine_status_t &status) {
  // These three act at once, all other buttons act when they are released.
  switch (b) {
    case BTN_HALT:
      port.purgeLines();
      port.realtime(RT_RESET);
      wheel.reset();
      arrows.reset();
      break;

    case BTN_HOLD:
      if (!shifted)
        port.realtime(RT_FEED_HOLD);
      break;

    case BTN_CYCLE_START:
      if (!shifted)
        port.realtime(RT_CYCLE_START);
      else if (status.machine_state == STATE_ALARM && mayCommand(status, true))
        port.line("$X");
      break;

    default:
      break;
  }
}

void Controls::onRelease(Button b, bool shifted, const machine_status_t &status) {
  if (shifted) {
    const int8_t macro = macroFor(b);
    if (macro >= 0 && mayCommand(status)) {
      char line[16];
      snprintf(line, sizeof(line), "G65 P%u", FIRST_MACRO + macro);
      port.line(line);
      snprintf(line, sizeof(line), "Macro P%u", FIRST_MACRO + macro);
      show(line);
    }
    return;
  }

  switch (b) {
    case BTN_SPINDLE:
      if (status.machine_state == STATE_HOLD)
        port.realtime(RT_SPINDLE_STOP);
      else if (mayCommand(status)) {
        if (status.spindle_on)
          port.line("M5");
        else {
          char line[16];
          snprintf(line, sizeof(line), "M3 S%ld", (long)rpm);
          port.line(line);
          rpm_changed = false;
        }
      }
      break;

    case BTN_MIST:
      port.realtime(RT_MIST_TOGGLE);
      break;

    case BTN_FLOOD:
      port.realtime(RT_FLOOD_TOGGLE);
      break;

    case BTN_HOME:
      if (mayCommand(status, true))
        port.line("$H");
      break;

    case BTN_SPINDLE_RESET:
      port.realtime(RT_SPINDLE_RESET);
      break;

    case BTN_FEED_RESET:
      port.realtime(RT_FEED_RESET);
      break;

    default:
      break;
  }
}

void Controls::overrideClicks(int32_t clicks, uint8_t plus, uint8_t minus) {
  for (; clicks > 0; clicks--)
    port.realtime(plus);
  for (; clicks < 0; clicks++)
    port.realtime(minus);
}

void Controls::changeRapid(int32_t clicks, const machine_status_t &status) {
  static const uint8_t level[] = { 25, 50, 100 };
  static const uint8_t command[] = { RT_RAPID_25, RT_RAPID_50, RT_RAPID_100 };

  // Reports lag behind, continue from the value just sent while the knob is being turned.
  if (!rapid_known || now - rapid_sent_ms >= RAPID_SETTLE_MS)
    rapid = status.rapid_override;

  int32_t i = rapid <= 25 ? 0 : rapid <= 50 ? 1 : 2;
  i = limit<int32_t>(i + clicks, 0, 2);
  if (level[i] != rapid)
    port.realtime(command[i]);
  rapid = level[i];
  rapid_known = true;
  rapid_sent_ms = now;
}

void Controls::pollKnobs(const PendantInput &in, const machine_status_t &status) {
  if (chord)
    return;

  const bool connected = status.machine_state != STATE_DISCONNECTED;

  // The wheel jogs without SL1 and SL2, wheel_jog.cpp does its own counting for that.
  select_counts = shift ? select_counts + in.wheel_counts : 0;
  const int32_t clicks = select_counts / WHEEL_COUNTS_PER_CLICK;
  select_counts %= WHEEL_COUNTS_PER_CLICK;

  const uint8_t old_mode = jog_mode.mode;
  const float old_step = wheelStep();

  if (in.buttons & bit(BTN_SL1)) {
    axis = wrap(axis + clicks, NUMBER_OF_AXES);
    jog_mode.mode = wrap(jog_mode.mode + in.feed_clicks, NUM_JOGMODES);
    jog_mode.modifier = wrap(jog_mode.modifier + in.spindle_clicks, NUM_JOG_MODIFIERS);

  } else if (in.buttons & bit(BTN_SL2)) {
    if (in.spindle_clicks) {
      rpm = limit<int32_t>(rpm + in.spindle_clicks * RPM_PER_CLICK, 0, MAX_RPM);
      rpm_changed = true;
      rpm_changed_ms = now;
    }
    float &base = jog_base[jog_mode.mode];
    base = limit(base + clicks * JOG_BASE_STEP[jog_mode.mode], JOG_BASE_MIN[jog_mode.mode],
                 JOG_BASE_MAX[jog_mode.mode]);
    if (in.feed_clicks && connected)
      changeRapid(in.feed_clicks, status);

  } else if (connected) {
    overrideClicks(in.feed_clicks, RT_FEED_PLUS_1, RT_FEED_MINUS_1);
    overrideClicks(in.spindle_clicks, RT_SPINDLE_PLUS_1, RT_SPINDLE_MINUS_1);
  }

  // Only step mode has the wheel's step at the top of the display, the others show their speed there.
  if (jog_mode.mode != old_mode || wheelStep() != old_step) {
    char text[sizeof(message)];
    const uint16_t um = lroundf(wheelStep() * 1000);
    snprintf(text, sizeof(text), "Wheel %u.%03u mm/click", um / 1000u, um % 1000u);
    show(text);
  }

  // A running spindle follows the new speed, a stopped one uses it at the next start.
  if (rpm_changed && status.spindle_on && status.mpg_control && status.machine_state == STATE_IDLE &&
      now - rpm_sent_ms >= RPM_INTERVAL_MS) {
    char line[16];
    snprintf(line, sizeof(line), "S%ld", (long)rpm);
    port.line(line);
    rpm_changed = false;
    rpm_sent_ms = now;
  }
}

float Controls::jogAmount() const {
  static const float divisor[NUM_JOG_MODIFIERS] = { 1, 10, 100, 1000 };
  return jog_base[jog_mode.mode] / divisor[jog_mode.modifier];
}

/// Distance per wheel click in mm.
float Controls::wheelStep() const {
  static const float increment[NUM_JOG_MODIFIERS] = { 1.0f, 0.1f, 0.01f, 0.001f };
  return jog_mode.mode == JOGMODE_STEP ? jogAmount() : increment[jog_mode.modifier];
}

void Controls::pollJog(const PendantInput &in, const machine_status_t &status) {
  const uint32_t held = in.buttons & ~shifted_presses & ~ignored_presses;
  const auto direction = [held](Button plus, Button minus) -> int8_t {
    return !!(held & bit(plus)) - !!(held & bit(minus));
  };

  ArrowJog::Request req = {};
  if (!chord) {
    req.dir[0] = direction(BTN_RIGHT, BTN_LEFT);
    req.dir[1] = direction(BTN_UP, BTN_DOWN);
    // Only X and Y are combined, as in the original key codes.
    if (!req.dir[0] && !req.dir[1])
      req.dir[2] = direction(BTN_RAISE, BTN_LOWER);
  }
  req.step = jog_mode.mode == JOGMODE_STEP;
  req.amount = jogAmount();

  const bool pressed = req.dir[0] || req.dir[1] || req.dir[2];
  const bool allowed = status.mpg_control && !control_pending &&
                       (status.machine_state == STATE_IDLE || status.machine_state == STATE_JOG);
  // Turning on for a moment after releasing SL1 or SL2 must not move the machine.
  if (in.wheel_counts)
    wheel_turned_ms = now;
  if (shift)
    wheel_selects = true;
  else if (now - wheel_turned_ms >= WHEEL_REST_MS)
    wheel_selects = false;
  const int32_t counts = wheel_selects ? 0 : in.wheel_counts;

  if (!status.mpg_control && !control_pending && (pressed || counts))
    show("Press SL1+SL2 first");

  if (pressed && wheel.active()) {
    wheel.stop();
    arrows.waitForIdle(status);
  }
  arrows.poll(req, status, allowed);

  WheelJog::Selection sel;
  sel.mode = req.step ? WheelJog::STEP : WheelJog::VELOCITY;
  sel.axis = "XYZ"[axis];
  sel.step = wheelStep();
  sel.max_feed = req.step ? ArrowJog::STEP_FEED : jogAmount();
  // A held arrow blocks the wheel. It must not cancel the arrow's jog, stop() only cancels its own.
  wheel.poll(now, counts, sel, allowed && !pressed);
}

void Controls::poll(uint32_t now_ms, const PendantInput &in, const machine_status_t &status) {
  now = now_ms;

  const bool connected = status.machine_state != STATE_DISCONNECTED;
  const uint32_t pressed = in.buttons & ~buttons, released = buttons & ~in.buttons;

  shift = chord || (in.buttons & SELECT_BUTTONS);

  if (connected) {
    pollControl(in, status);
    shift = chord || (in.buttons & SELECT_BUTTONS);
  } else {
    // Nothing can be sent. Presses made now are not acted on when the link comes back.
    wheel.reset();
    arrows.reset();
    control_pending = false;
    chord = (in.buttons & SELECT_BUTTONS) == SELECT_BUTTONS;
    last_input_ms = now;
    rapid_known = false;
  }

  for (uint8_t i = 0; i < NUM_COMMAND_BUTTONS; i++) {
    const Button b = (Button)i;
    if (pressed & bit(b)) {
      shifted_presses = shift ? shifted_presses | bit(b) : shifted_presses & ~bit(b);
      const bool ignore = !connected || (chord && b != BTN_HALT);
      ignored_presses = ignore ? ignored_presses | bit(b) : ignored_presses & ~bit(b);
      if (!ignore)
        onPress(b, shift, status);
    } else if ((released & bit(b)) && connected && !(ignored_presses & bit(b)))
      onRelease(b, shifted_presses & bit(b), status);
  }
  buttons = in.buttons;

  pollKnobs(in, status);
  if (connected)
    pollJog(in, status);

  if (message_stays && in.buttons)
    message[0] = '\0';
  if (message[0] && !message_stays && now - message_ms >= MESSAGE_MS)
    message[0] = '\0';
}

void Controls::onError(uint8_t code) {
  arrows.onError();
  char text[sizeof(message)];
  snprintf(text, sizeof(text), "Error %u", code);
  show(text);
}

void Controls::describe(machine_status_t &status) const {
  status.jog_mode = jog_mode;
  status.jog_stepsize = jogAmount();
  status.jog_axis = axis;
  status.shifted = shift;
  if (buttons & bit(BTN_SL2) && !chord)
    status.spindle_rpm = rpm;
  memcpy(status.message, message, sizeof(status.message));
}
