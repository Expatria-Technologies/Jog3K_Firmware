#ifndef APP_SCREEN_H_
#define APP_SCREEN_H_

#include "machine_status.h"

void init_screen();

/// Redraws what has changed since the last call.
void draw_screen(const machine_status_t &status);

/// Clears the screen and shows one line, for the LED test.
void draw_text(const char *text);

/// The next draw_screen() draws everything.
void redraw_screen();

#endif
