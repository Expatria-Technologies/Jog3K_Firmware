#ifndef APP_NEOPIXELS_H_
#define APP_NEOPIXELS_H_

#include "board.h"
#include "machine_status.h"

void init_neopixels();
void update_neopixels(const machine_status_t &status);

/// Lights a single LED, for the LED test.
void show_single_led(Led led);

#endif
