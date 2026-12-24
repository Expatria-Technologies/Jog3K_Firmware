#include "wheel_jog.h"

namespace {

const uint32_t NOMINAL_POLL_MS = 20;  // used when the measured time is unusable
const uint32_t STOP_MS = 100;         // jog is cancelled this long after the last wheel count
const uint32_t MERGE_MS = 20;         // STEP merge window, and minimum time between CONT/VELO jogs
const int32_t MAX_PENDING = 32;       // clicks queued in STEP mode
const uint8_t MAX_LINES = 8;          // STEP lines sent per poll
const float REF_CLICKS_PER_S = 10.0f; // wheel speed that gives the maximum feed in VELO mode
const float MAX_RAMP = 2.0f;          // feed can at most double from one poll to the next
const float BRAKE_RATIO = 0.55f;      // a drop below this fraction cancels the running jog
const float MIN_SPEED_FACTOR = 0.25f;
const float MIN_FEED = 100.0f;
const float MAX_FEED = 10000.0f;

float scaledFeed(const WheelJog::Selection &sel) {
  static const float ratio[] = { 1.0f, 5.0f, 15.0f, 30.0f };
  return sel.max_feed * (sel.scale < 4 ? ratio[sel.scale] : 1.0f);
}

}

void WheelJog::reset() {
  remainder = pending = last_sign = 0;
  feed = 0;
  last_move_ms = 0;
  jog_active = false;
}

void WheelJog::cancel() {
  if (jog_active) {
    out.cancel();
    jog_active = false;
  }
}

void WheelJog::stop() {
  cancel();
  reset();
}

void WheelJog::send(const Selection &sel, float distance, float feed) {
  out.jog(sel.axis, distance, feed < sel.max_feed ? feed : sel.max_feed);
  jog_active = true;
}

int32_t WheelJog::clicks(int32_t counts) {
  remainder += counts;
  int32_t n = remainder / counts_per_click;
  remainder -= n * counts_per_click;
  return n;
}

void WheelJog::drainSteps(uint32_t now_ms, const Selection &sel) {
  if (merge_start_ms != 0 && now_ms - merge_start_ms < MERGE_MS)
    return;

  const float feed = scaledFeed(sel);
  for (uint8_t n = 0; pending != 0 && n < MAX_LINES; n++) {
    send(sel, pending > 0 ? sel.step : -sel.step, feed);
    pending += pending > 0 ? -1 : 1;
  }
  last_send_ms = now_ms;
  if (pending == 0)
    merge_start_ms = 0;
}

void WheelJog::dispatch(uint32_t now_ms, uint32_t dt_ms, int32_t counts, const Selection &sel) {
  const int32_t sign = counts > 0 ? 1 : -1;

  if (last_sign != 0 && sign != last_sign) {
    out.cancel();
    jog_active = false;
    feed = 0;
  }
  last_sign = sign;

  const int32_t n = clicks(counts);
  if (n == 0)
    return;

  const float base = sel.mode == VELO ? sel.max_feed : scaledFeed(sel);
  const float clicks_per_s = ((float)(counts * sign) / (float)counts_per_click) * (1000.0f / (float)dt_ms);
  float factor = clicks_per_s / REF_CLICKS_PER_S;
  if (factor < MIN_SPEED_FACTOR)
    factor = MIN_SPEED_FACTOR;

  float target = base * factor;
  if (target < MIN_FEED)
    target = MIN_FEED;
  else if (target > MAX_FEED)
    target = MAX_FEED;

  if (jog_active && feed > 0 && target < feed * BRAKE_RATIO)
    cancel();
  if (feed > 0 && target > feed * MAX_RAMP)
    target = feed * MAX_RAMP;
  feed = target;

  // As in Modulus the clicks are dropped here, a fast spin travels less than the wheel shows.
  if (last_send_ms != 0 && now_ms - last_send_ms < MERGE_MS)
    return;

  send(sel, (float)n * sel.step, feed);
  last_send_ms = now_ms;
}

void WheelJog::poll(uint32_t now_ms, int32_t counts, const Selection &sel, bool allowed) {
  uint32_t dt_ms = now_ms - last_poll_ms;
  last_poll_ms = now_ms;
  if (dt_ms == 0 || dt_ms > 1000)
    dt_ms = NOMINAL_POLL_MS;

  if (sel.mode != last_mode) {
    stop();
    last_mode = sel.mode;
  }

  if (counts != 0)
    last_move_ms = now_ms;

  if (!allowed || sel.axis == 0) {
    stop();
    return;
  }

  if (counts != 0) {
    if (sel.mode == STEP) {
      const int32_t n = clicks(counts);
      if (n != 0) {
        if (pending == 0)
          merge_start_ms = now_ms;
        pending += n;
        if (pending > MAX_PENDING)
          pending = MAX_PENDING;
        else if (pending < -MAX_PENDING)
          pending = -MAX_PENDING;
      }
    } else
      dispatch(now_ms, dt_ms, counts, sel);
  } else if (last_move_ms == 0 || now_ms - last_move_ms >= STOP_MS) {
    // The wheel has stopped: unsent clicks are discarded, never sent late.
    pending = remainder = 0;
    merge_start_ms = 0;
    if (sel.mode != STEP) {
      feed = 0;
      last_sign = 0;
    }
    cancel();
  }

  if (sel.mode == STEP && pending != 0)
    drainSteps(now_ms, sel);
}
