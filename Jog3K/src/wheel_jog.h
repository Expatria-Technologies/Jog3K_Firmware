#ifndef WHEEL_JOG_H_
#define WHEEL_JOG_H_

#include <stdint.h>

/**
 * Handwheel jogging, a port of Modulus ext_encoder_jog.zig and ext_encoder_poll_ops.zig.
 * test/host checks it against output recorded from the Modulus code, so keep the order of the
 * steps and the constants when changing it.
 *
 * Has to be polled at a fixed rate: wheel speed is derived from the time between polls.
 */
class WheelJog {
public:
  enum Mode : uint8_t {
    STEP,  // one $J= per click, distance is exact while the wheel keeps moving
    CONT,  // Jog3K "slow": feed follows wheel speed, scaled by the step size
    VELO   // Jog3K "fast": feed follows wheel speed only
  };

  struct Output {
    virtual void jog(char axis, float distance, float feed) = 0;
    virtual void cancel() = 0;
  };

  struct Selection {
    Mode mode;
    char axis;       // 0 when no axis is selected
    uint8_t scale;   // 0 - 3 for the 0.001, 0.01, 0.1 and 1 mm steps
    float step;      // distance per click in mm
  };

  // Jog feed at the reference wheel speed in mm/min. Modulus also uses it as the upper limit for
  // every jog, so raising it raises both.
  static constexpr float BASE_FEED = 1000.0f;

  WheelJog(Output &out, uint8_t counts_per_click) : out(out), counts_per_click(counts_per_click) {}

  /// counts: encoder counts since the last poll. allowed: control is granted and state is Idle or Jog.
  void poll(uint32_t now_ms, int32_t counts, const Selection &sel, bool allowed);

  /// Forgets all motion without sending a cancel, for when the controller has stopped by itself.
  void reset();

  /// Cancels a jog that may be running and forgets all motion.
  void stop();

  bool active() const { return jog_active; }

private:
  void dispatch(uint32_t now_ms, uint32_t dt_ms, int32_t counts, const Selection &sel);
  void drainSteps(uint32_t now_ms, const Selection &sel);
  int32_t clicks(int32_t counts);
  void send(char axis, float distance, float feed);
  void cancel();

  Output &out;
  const uint8_t counts_per_click;
  Mode last_mode = STEP;
  int32_t remainder = 0;
  int32_t pending = 0;
  int32_t last_sign = 0;
  float feed = 0;
  bool jog_active = false;
  uint32_t last_poll_ms = 0;
  uint32_t last_send_ms = 0;
  uint32_t last_move_ms = 0;
  uint32_t merge_start_ms = 0;
};

#endif
