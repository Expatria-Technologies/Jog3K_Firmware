#ifndef GRBL_MESSAGES_H_
#define GRBL_MESSAGES_H_

#include <stddef.h>
#include <stdint.h>

// Real-time bytes sent by the pendant, see grblHAL grbl.h.
enum GrblRealtime : uint8_t {
  RT_RESET = 0x18,
  RT_STATUS = '?',
  RT_CYCLE_START = '~',
  RT_FEED_HOLD = '!',
  RT_JOG_CANCEL = 0x85,
  RT_STATUS_ALL = 0x87,
  RT_MPG_TOGGLE = 0x8B,
  RT_FEED_RESET = 0x90,
  RT_FEED_PLUS_1 = 0x93,
  RT_FEED_MINUS_1 = 0x94,
  RT_RAPID_100 = 0x95,
  RT_RAPID_50 = 0x96,
  RT_RAPID_25 = 0x97,
  RT_SPINDLE_RESET = 0x99,
  RT_SPINDLE_PLUS_1 = 0x9C,
  RT_SPINDLE_MINUS_1 = 0x9D,
  RT_SPINDLE_STOP = 0x9E,
  RT_FLOOD_TOGGLE = 0xA0,
  RT_MIST_TOGGLE = 0xA1
};

// The macro buttons run P3000.macro to P3006.macro from the controller's SD card. The numbers are
// kept clear of those used by the ATC plugin (P200, P201, P390 to P396) and by grblHAL (below 100).
const uint16_t FIRST_MACRO = 3000;

struct JogMove {
  char axis;
  float distance;
};

/// Formats a relative jog in mm, e.g. "$J=G91 G21 X0.1000 F1000.0". Returns the length.
size_t formatJog(char *buf, size_t size, const JogMove *moves, size_t num_moves, float feed);

#endif
