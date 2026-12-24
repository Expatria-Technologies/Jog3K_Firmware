#ifndef RESTART_H_
#define RESTART_H_

#include <stddef.h>

/// Writes why the pendant has started, in at most 21 characters. Call once after each start.
///   Start: power on     power was switched on or dropped too low, the RP2040 cannot tell which
///   Start: reset pin    the RUN pin was pulled low
///   Start: hang         core 0 stopped running and the watchdog restarted it
///   Crash 1: 10001234   a hard fault on core 1, at this address
///   Start: software     restarted after flashing or by the debugger
void restartReason(char *text, size_t size);

#endif
