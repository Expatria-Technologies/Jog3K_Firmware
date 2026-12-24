#ifndef ARROW_JOG_H_
#define ARROW_JOG_H_

#include <stdint.h>

#include "machine_status.h"

/**
 * Jogging with the arrow, raise and lower buttons.
 *
 * Step mode moves one step per press. Fast and slow jog for as long as the button is held, as a
 * chain of short segments that is only extended while position reports show the machine moving.
 * At most LOOKAHEAD_S of motion is outstanding, so it stops by itself if the link is lost.
 */
class ArrowJog {
public:
  struct Output {
    virtual bool jogLine(const char *line) = 0;
    virtual void cancel() = 0;
  };

  struct Request {
    int8_t dir[NUMBER_OF_AXES];  // -1, 0 or 1 for each axis
    bool step;
    float amount;                // mm for step, mm/min otherwise
  };

  static constexpr float STEP_FEED = 1000.0f;  // mm/min in step mode, also for the wheel
  static constexpr float LOOKAHEAD_S = 0.5f;
  static constexpr float SEGMENT_S = 0.1f;

  explicit ArrowJog(Output &out) : out(out) {}

  /// allowed: control is granted and state is Idle or Jog.
  void poll(const Request &req, const machine_status_t &status, bool allowed);

  /// The controller rejected a line. Stops until the buttons are released.
  void onError();

  /// The controller has stopped by itself. Nothing is sent until the buttons are released.
  void reset();

  /// Another jog was cancelled, wait for it to come to rest before starting.
  void waitForIdle(const machine_status_t &status);

  bool active() const { return running; }

private:
  void stop(const machine_status_t &status);
  bool sendSegment(float distance);

  Output &out;
  Request current = {};
  bool running = false;
  bool blocked = false;  // until all buttons are released
  bool waiting = false;  // for the previous jog to come to rest
  uint32_t wait_from = 0;
  machine_coords_t start = {};
  float sent = 0;
};

#endif
