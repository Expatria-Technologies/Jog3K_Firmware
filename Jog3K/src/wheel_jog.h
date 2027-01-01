#ifndef WHEEL_JOG_H_
#define WHEEL_JOG_H_

#include <math.h>
#include <stdint.h>

/**
 * Handwheel jogging.
 *
 * Step mode moves the same distance and stops at the same time as Modulus ext_encoder_jog.zig and
 * ext_encoder_poll_ops.zig, and test/host checks that against output recorded from the Modulus code.
 * There are two differences. Modulus sends a line for each click, here clicks are merged to save traffic.
 * And here a change of direction cancels the jog.
 *
 * The velocity mode is our own. Modulus takes the wheel speed from the counts of a single poll, and one
 * count in 10 ms already looks like 25 clicks per second, so its feed is always at the limit.
 */
class WheelJog {
public:
  enum Mode : uint8_t {
    STEP,     // every click counts, at a fixed feed
    VELOCITY  // feed follows wheel speed up to the limit
  };

  struct Output {
    virtual void jog(char axis, float distance, float feed) = 0;
    virtual void cancel() = 0;
  };

  struct Selection {
    Mode mode;
    char axis;       // 0 when no axis is selected
    float step;      // distance per click in mm
    float max_feed;  // in mm/min
  };

  WheelJog(Output &out, uint8_t counts_per_click) : out(out), counts_per_click(counts_per_click) {}

  /// counts: encoder counts since the last poll. allowed: control is granted and state is Idle or Jog.
  void poll(uint32_t now_ms, int32_t counts, const Selection &sel, bool allowed);

  /// Forgets all motion without sending a cancel, for when the controller has stopped by itself.
  void reset();

  /// Cancels a jog that may be running and forgets all motion.
  void stop();

  bool active() const { return jog_active; }

private:
  void drainVelocity(uint32_t now_ms, const Selection &sel);
  void drainSteps(uint32_t now_ms, const Selection &sel);
  void addSpeed(uint32_t now_ms, int32_t n);
  int32_t clicks(int32_t counts);
  void send(const Selection &sel, float distance, float feed);
  void cancel();

  Output &out;
  const uint8_t counts_per_click;
  Mode last_mode = STEP;
  int32_t remainder = 0;
  int32_t pending = 0;
  int32_t last_sign = 0;
  float clicks_per_s = 0;
  float budget = INFINITY;  // mm that can be sent without the machine falling behind the wheel
  bool jog_active = false;
  uint32_t last_poll_ms = 0;
  uint32_t last_send_ms = 0;
  uint32_t last_move_ms = 0;

  // The latest clicks, for the wheel speed
  static const uint8_t NUM_TIMES = 16;
  struct { uint32_t ms; int32_t total; } times[NUM_TIMES] = {};
  uint8_t num_times = 0;
};

#endif
