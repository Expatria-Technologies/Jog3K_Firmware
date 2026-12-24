#include <stdio.h>

#include "grbl_messages.h"

size_t formatJog(char *buf, size_t size, const JogMove *moves, size_t num_moves, float feed) {
  int len = snprintf(buf, size, "$J=G91 G21");

  for (size_t i = 0; i < num_moves; i++)
    len += snprintf(buf + len, size - len, " %c%.4f", moves[i].axis, (double)moves[i].distance);

  return len + snprintf(buf + len, size - len, " F%.1f", (double)feed);
}
