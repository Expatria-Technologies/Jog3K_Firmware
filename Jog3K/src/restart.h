#ifndef RESTART_H_
#define RESTART_H_

#include <stddef.h>

/// Whether the pendant restarted by itself because of a firmware fault, and what to show about it in
/// at most 21 characters. Call once after each start.
///   Crash 1: 10001234   a hard fault on core 1, at this address
///   Crash: hang         core 0 stopped running and the watchdog restarted it
bool restartedByFault(char *text, size_t size);

#endif
