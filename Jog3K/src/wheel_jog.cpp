#include <math.h>

#include "wheel_jog.h"

namespace {

const uint32_t NOMINAL_POLL_MS = 20;  // used when the measured time is unusable
const uint32_t STOP_MS = 100;         // jog is cancelled this long after the last wheel count
const uint32_t MERGE_MS = 20;         // at most one line in this time, clicks in between are merged
const int32_t MAX_PENDING = 32;       // clicks merged into one line in STEP mode

const uint32_t SPEED_WINDOW_MS = 100; // time over which the wheel speed is averaged
const float FEED_MARGIN = 1.67f;      // feed above the speed of the wheel, so that the machine keeps up
const float CLICK_S = 0.06f;          // a single click has to be done before STOP_MS, also while accelerating

}

void WheelJog::reset() {
  remainder = pending = last_sign = 0;
  clicks_per_s = 0;
  budget = INFINITY;  // poll() limits it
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
  if (last_send_ms != 0 && now_ms - last_send_ms < MERGE_MS)
    return;

  send(sel, (float)pending * sel.step, sel.max_feed);
  pending = 0;
  last_send_ms = now_ms;
}

// The clicks of a wheel with detents come in bursts, so speed is measured from click to click. The
// times are kept when the wheel stops: the next click then shows how slow it is.
void WheelJog::addSpeed(uint32_t now_ms, int32_t n) {
  const int32_t total = (num_times ? times[0].total : 0) + (n < 0 ? -n : n);

  clicks_per_s = 0;
  for (uint8_t i = 0; i < num_times; i++) {
    const uint32_t age_ms = now_ms - times[i].ms;
    if (i > 0 && age_ms > SPEED_WINDOW_MS)
      break;
    if (age_ms > 0)
      clicks_per_s = (float)(total - times[i].total) * 1000.0f / (float)age_ms;
  }

  for (uint8_t i = NUM_TIMES - 1; i > 0; i--)
    times[i] = times[i - 1];
  times[0] = { now_ms, total };
  if (num_times < NUM_TIMES)
    num_times++;
}

void WheelJog::drainVelocity(uint32_t now_ms, const Selection &sel) {
  if (last_send_ms != 0 && now_ms - last_send_ms < MERGE_MS)
    return;

  const int32_t wanted = pending < 0 ? -pending : pending;
  int32_t n = (int32_t)(budget / sel.step);
  if (n > wanted)
    n = wanted;
  if (n == 0)
    return;

  const float feed = clicks_per_s * sel.step * 60.0f * FEED_MARGIN;
  const float min_feed = sel.step * 60.0f / CLICK_S;
  const float distance = (float)n * sel.step;
  send(sel, pending > 0 ? distance : -distance, feed > min_feed ? feed : min_feed);
  budget -= distance;
  last_send_ms = now_ms;

  // Clicks that are too fast for the machine are dropped. Otherwise it would go on moving after
  // the wheel has slowed down.
  pending = wanted == n ? 0 : pending > 0 ? 1 : -1;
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
        // The controller can have many seconds of moves queued. Without a cancel it would finish those
        // first, and as the wheel keeps turning it is not seen as stopped either.
        const int32_t sign = n > 0 ? 1 : -1;
        if (last_sign != 0 && sign != last_sign) {
          cancel();
          pending = 0;
        }
        last_sign = sign;

        pending += n;
        if (pending > MAX_PENDING)
          pending = MAX_PENDING;
        else if (pending < -MAX_PENDING)
          pending = -MAX_PENDING;
      }
    } else {
      const int32_t sign = counts > 0 ? 1 : -1;
      if (last_sign != 0 && sign != last_sign) {
        out.cancel();
        jog_active = false;
        pending = remainder = 0;
      }
      last_sign = sign;

      const int32_t n = clicks(counts);
      if (n != 0) {
        pending += n;
        addSpeed(now_ms, n);
      }
    }
  } else if (last_move_ms == 0 || now_ms - last_move_ms >= STOP_MS) {
    // The wheel has stopped: unsent clicks are discarded, never sent late.
    pending = remainder = 0;
    last_sign = 0;
    cancel();
  }

  if (sel.mode == STEP) {
    if (pending != 0)
      drainSteps(now_ms, sel);
    return;
  }

  // What the machine can travel in the time the wheel takes to stop, but at least one click.
  const float mm_per_ms = sel.max_feed / 60000.0f;
  budget = fminf(budget + mm_per_ms * dt_ms, fmaxf(mm_per_ms * STOP_MS, sel.step * 1.001f));
  if (pending != 0)
    drainVelocity(now_ms, sel);
}
