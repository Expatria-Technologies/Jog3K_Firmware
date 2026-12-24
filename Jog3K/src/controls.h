#ifndef CONTROLS_H_
#define CONTROLS_H_

#include <stdint.h>

#include "arrow_jog.h"
#include "grbl_messages.h"
#include "machine_status.h"
#include "wheel_jog.h"

// Button numbers, in the order the pendant has always used. With SL1 or SL2 held the same button
// has a second function, see the table in README.MD.
enum Button : uint8_t {
  BTN_HALT,
  BTN_HOLD,
  BTN_CYCLE_START,
  BTN_SPINDLE,
  BTN_MIST,
  BTN_FLOOD,
  BTN_HOME,
  BTN_SPINDLE_RESET,
  BTN_FEED_RESET,
  BTN_UP,
  BTN_DOWN,
  BTN_LEFT,
  BTN_RIGHT,
  BTN_RAISE,
  BTN_LOWER,
  NUM_COMMAND_BUTTONS,
  BTN_SL1 = NUM_COMMAND_BUTTONS,
  BTN_SL2,
  NUM_BUTTONS
};

struct PendantInput {
  uint32_t buttons;        // one bit for each Button that is down, debounced
  int32_t wheel_counts;    // since the last poll
  int32_t feed_clicks;
  int32_t spindle_clicks;
};

const uint8_t WHEEL_COUNTS_PER_CLICK = 4;

/// Where messages to grblHAL go.
struct GrblPort {
  virtual bool realtime(uint8_t c) = 0;
  virtual bool line(const char *text) = 0;
  virtual void purgeLines() = 0;
};

/// Turns buttons, knobs and the wheel into grblHAL messages. Has no hardware dependencies.
class Controls : WheelJog::Output, ArrowJog::Output {
public:
  static const uint32_t CONTROL_TIMEOUT_MS = 30000;

  explicit Controls(GrblPort &port) : port(port), wheel(*this, WHEEL_COUNTS_PER_CLICK), arrows(*this) {}

  /// Call every 10 ms.
  void poll(uint32_t now_ms, const PendantInput &in, const machine_status_t &status);

  /// The controller answered error:<code>.
  void onError(uint8_t code);

  /// Shows a message until a button is pressed or there is something else to show.
  void announce(const char *text);

  /// Adds the pendant's own selections and message to the status for the display.
  void describe(machine_status_t &status) const;

private:
  void onPress(Button b, bool shifted, const machine_status_t &status);
  void onRelease(Button b, bool shifted, const machine_status_t &status);
  void pollControl(const PendantInput &in, const machine_status_t &status);
  void pollKnobs(const PendantInput &in, const machine_status_t &status);
  void pollJog(const PendantInput &in, const machine_status_t &status);
  void toggleControl(const machine_status_t &status);
  void sendControlToggle(const machine_status_t &status);
  void changeRapid(int32_t clicks, const machine_status_t &status);
  void overrideClicks(int32_t clicks, uint8_t plus, uint8_t minus);
  bool mayCommand(const machine_status_t &status, bool in_alarm = false);
  void stopJogs(const machine_status_t &status);
  float jogAmount() const;
  float wheelStep() const;
  void show(const char *text);

  // WheelJog::Output and ArrowJog::Output
  void jog(char axis, float distance, float feed) override;
  bool jogLine(const char *line) override { return port.line(line); }
  void cancel() override;

  GrblPort &port;
  WheelJog wheel;
  ArrowJog arrows;

  uint32_t now = 0;
  uint32_t buttons = 0;          // as of the last poll
  uint32_t shifted_presses = 0;  // buttons that went down with SL1 or SL2 held
  uint32_t ignored_presses = 0;  // buttons that went down while SL1 and SL2 were both held
  bool shift = false;
  bool chord = false;            // SL1 and SL2 were pressed together and are not both released yet

  bool wheel_selects = false;    // the wheel is or was used with SL1 or SL2 and has not rested since
  uint32_t wheel_turned_ms = 0;
  int32_t select_counts = 0;     // wheel counts used for selections, not yet a full click

  bool control_pending = false;  // waiting for the result of 0x8B
  bool control_before = false;
  bool control_report_asked = false;
  uint32_t control_sent_ms = 0;
  uint32_t last_input_ms = 0;

  jog_mode_t jog_mode = { JOGMODE_FAST, 0 };
  uint8_t axis = 0;
  float jog_base[NUM_JOGMODES] = { 15000, 1500, 1 };  // mm/min, mm/min, mm

  int32_t rpm = 1000;
  bool rpm_changed = false;
  uint32_t rpm_changed_ms = 0;
  uint32_t rpm_sent_ms = 0;

  uint8_t rapid = 100;
  uint32_t rapid_sent_ms = 0;
  bool rapid_known = false;

  char message[sizeof(machine_status_t::message)] = "";
  uint32_t message_ms = 0;
  bool message_stays = false;  // until a button is pressed
};

#endif
