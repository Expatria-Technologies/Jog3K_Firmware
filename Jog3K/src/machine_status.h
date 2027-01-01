#ifndef MACHINE_STATUS_H_
#define MACHINE_STATUS_H_

#include <stdint.h>

// The pendant's own view of the machine. grbl_link.cpp fills it from the message parser, whose
// headers are only included there because their type names overlap with these.

enum machine_state_t : uint8_t {
  STATE_DISCONNECTED = 0,
  STATE_ALARM,
  STATE_CYCLE,
  STATE_HOLD,
  STATE_TOOL_CHANGE,
  STATE_IDLE,
  STATE_HOMING,
  STATE_JOG,
  STATE_OTHER = 254  // check mode and sleep
};

enum usb_state_t : uint8_t {
  USB_STARTING = 0,   // core 0 has not reported yet
  USB_NO_DEVICE,      // host build: no bridge found
  USB_NO_ANSWER,      // host build: the bridge does not answer, or its firmware does not match
  USB_NO_SIGNAL,      // device build: the PC has not sent anything
  USB_NOT_READY,      // device build: the PC has seen the pendant but has not finished setting it up
  USB_PORT_CLOSED,    // device build: no program has opened the port
  USB_READY
};

enum JogModeSelection : uint8_t { JOGMODE_FAST, JOGMODE_SLOW, JOGMODE_STEP, NUM_JOGMODES };

const uint8_t NUM_JOG_MODIFIERS = 4;  // divide by 1, 10, 100, 1000
const uint8_t NUMBER_OF_AXES = 3;     // selectable for jogging

struct jog_mode_t {
  uint8_t mode;
  uint8_t modifier;
};

union machine_coords_t {
  float values[4];
  struct {
    float x, y, z, a;
  };
};

struct machine_status_t {
  // From the controller
  machine_state_t machine_state;
  usb_state_t usb_state;
  uint8_t machine_substate;  // alarm code when in alarm
  bool homed;
  bool mpg_control;          // the pendant has control, from |MPG:
  uint16_t feed_override;
  uint16_t rapid_override;
  uint16_t spindle_override;
  bool spindle_on;
  bool flood;
  bool mist;
  int32_t spindle_rpm;
  float feed_rate;
  uint8_t current_wcs;       // 0 = G54 ... 8 = G59.3
  machine_coords_t coordinate;
  uint32_t reports;          // number of status reports received

  // USB packets to the bridge since power-up, as counted when one was last sent again
  uint32_t packets_sent;
  uint32_t packets_resent;
  bool show_resent;          // that was a moment ago

  // From the pendant's own controls
  jog_mode_t jog_mode;
  float jog_stepsize;        // mm/min for fast and slow, mm for step
  uint8_t jog_axis;
  bool shifted;              // SL1 or SL2 is held
  char message[22];          // one line of the display
};

/// The wheel and the arrows need control, also in a tool change.
inline bool canJog(const machine_status_t &status) {
  if (!status.mpg_control)
    return false;
  switch (status.machine_state) {
    case STATE_IDLE:
    case STATE_JOG:
    case STATE_TOOL_CHANGE:
      return true;
    default:
      return false;
  }
}

#endif
