#include <Arduino.h>

#include "board.h"
#include "inputs.h"
#include "pio_encoder.h"
#include "quadrature.h"

// In the order of enum Button
static const uint8_t BUTTON_PIN[] = {
  HALTBUTTON, HOLDBUTTON, RUNBUTTON, SPINDLEBUTTON, MISTBUTTON, FLOODBUTTON, HOMEBUTTON, SPINOVER_RESET, FEEDOVER_RESET,
  UPBUTTON, DOWNBUTTON, LEFTBUTTON, RIGHTBUTTON, RAISEBUTTON, LOWERBUTTON, JOG_SELECT, JOG_SELECT2
};
static_assert(sizeof(BUTTON_PIN) == NUM_BUTTONS, "one pin for each button");

static const int KNOB_COUNTS_PER_CLICK = 2;

static PioEncoder wheel(WHEEL_PIN);
static Quadrature_encoder<FEED_DATA_PIN, FEED_CLK_PIN> feed_knob;
static Quadrature_encoder<SPINDLE_DATA_PIN, SPINDLE_CLK_PIN> spindle_knob;

void init_inputs() {
  for (uint8_t pin : BUTTON_PIN)
    pinMode(pin, INPUT_PULLUP);

  wheel.begin();
  wheel.flip(true);
  feed_knob.begin(pull_direction::up, resolution::full);
  spindle_knob.begin(pull_direction::up, resolution::full);
}

// Counts that do not make up a full click yet stay for the next call.
static int32_t clicksSince(int32_t &used, int32_t count) {
  const int32_t clicks = (count - used) / KNOB_COUNTS_PER_CLICK;
  used += clicks * KNOB_COUNTS_PER_CLICK;
  return clicks;
}

void read_inputs(PendantInput &in) {
  static uint32_t last_raw = 0;
  static int32_t last_wheel = 0, feed_used = 0, spindle_used = 0;

  uint32_t raw = 0;
  for (uint8_t i = 0; i < NUM_BUTTONS; i++)
    if (!digitalRead(BUTTON_PIN[i]))
      raw |= 1u << i;
  const uint32_t unstable = raw ^ last_raw;
  in.buttons = (in.buttons & unstable) | (raw & ~unstable);
  last_raw = raw;

  const int32_t count = wheel.getCount();
  in.wheel_counts = count - last_wheel;
  last_wheel = count;

  in.feed_clicks = clicksSince(feed_used, feed_knob.getCount());
  in.spindle_clicks = clicksSince(spindle_used, spindle_knob.getCount());
}
