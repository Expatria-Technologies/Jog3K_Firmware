#ifndef INPUTS_H_
#define INPUTS_H_

#include "controls.h"

void init_inputs();

/// Call every 10 ms. Buttons are debounced over two calls, counts are since the last call.
void read_inputs(PendantInput &in);

#endif
