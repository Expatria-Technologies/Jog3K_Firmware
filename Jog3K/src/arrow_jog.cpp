#include <math.h>
#include <string.h>

#include "arrow_jog.h"
#include "grbl_messages.h"
#include "wheel_jog.h"

static const char AXES[] = "XYZ";
static const float MIN_SEGMENT_MM = 0.01f;

static bool sameDirection(const ArrowJog::Request &a, const ArrowJog::Request &b) {
  return memcmp(a.dir, b.dir, sizeof(a.dir)) == 0;
}

static uint8_t numAxes(const ArrowJog::Request &req) {
  uint8_t n = 0;
  for (int8_t d : req.dir)
    n += d != 0;
  return n;
}

bool ArrowJog::sendSegment(float distance) {
  JogMove moves[NUMBER_OF_AXES];
  size_t n = 0;
  char line[64];

  // The feed applies along the path, split the distance over the axes accordingly.
  const float per_axis = current.step ? distance : distance / sqrtf(numAxes(current));
  for (uint8_t i = 0; i < NUMBER_OF_AXES; i++)
    if (current.dir[i])
      moves[n++] = { AXES[i], current.dir[i] * per_axis };

  formatJog(line, sizeof(line), moves, n, current.step ? WheelJog::BASE_FEED : current.amount);
  return out.jogLine(line);
}

void ArrowJog::waitForIdle(const machine_status_t &status) {
  waiting = true;
  wait_from = status.reports;
}

void ArrowJog::stop(const machine_status_t &status) {
  if (running && !current.step) {
    out.cancel();
    waitForIdle(status);
  }
  running = false;
}

void ArrowJog::onError() {
  if (running) {
    if (!current.step)
      out.cancel();
    reset();
  }
}

void ArrowJog::reset() {
  running = waiting = false;
  blocked = true;
}

void ArrowJog::poll(const Request &req, const machine_status_t &status, bool allowed) {
  const bool pressed = numAxes(req) != 0;

  // The first report after a cancel can still be from before it.
  if (waiting && status.reports - wait_from >= 2 && status.machine_state != STATE_JOG)
    waiting = false;

  if (!pressed || !allowed) {
    stop(status);
    blocked = pressed;
    return;
  }

  if (blocked)
    return;

  if (running && (!sameDirection(req, current) || req.step != current.step || req.amount != current.amount))
    stop(status);

  if (!running) {
    if (waiting)
      return;
    current = req;
    start = status.coordinate;
    sent = 0;
    running = true;
    if (current.step) {
      sendSegment(current.amount);
      return;
    }
  }

  if (current.step)
    return;

  float moved = 0;
  for (uint8_t i = 0; i < NUMBER_OF_AXES; i++)
    moved += (status.coordinate.values[i] - start.values[i]) * current.dir[i];
  moved /= sqrtf(numAxes(current));

  const float mm_per_s = current.amount / 60.0f;
  const float segment = fmaxf(mm_per_s * SEGMENT_S, MIN_SEGMENT_MM);
  const float lookahead = fmaxf(mm_per_s * LOOKAHEAD_S, 2 * MIN_SEGMENT_MM);

  while (sent - moved + segment <= lookahead * 1.001f && sendSegment(segment))
    sent += segment;
}
