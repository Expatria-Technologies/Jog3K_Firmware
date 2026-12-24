#include <math.h>
#include <stdint.h>
#include <stdio.h>

#include "grbl_messages.h"

// Writes a letter and a number, for example " X-0.5000". printf cannot do this: PlatformIO links
// the pendant without support for %f, which then prints nothing at all.
static size_t formatWord(char *buf, size_t size, char letter, float value, int decimals) {
  uint32_t scale = 1;
  for (int i = 0; i < decimals; i++)
    scale *= 10;

  const double magnitude = fabs((double)value);
  uint32_t whole = (uint32_t)magnitude;
  uint32_t fraction = (uint32_t)lrint((magnitude - whole) * scale);
  if (fraction == scale) {
    whole++;
    fraction = 0;
  }
  return snprintf(buf, size, " %c%s%lu.%0*lu", letter, value < 0 ? "-" : "", (unsigned long)whole, decimals,
                  (unsigned long)fraction);
}

size_t formatJog(char *buf, size_t size, const JogMove *moves, size_t num_moves, float feed) {
  size_t len = snprintf(buf, size, "$J=G91 G21");

  for (size_t i = 0; i < num_moves; i++)
    len += formatWord(buf + len, size - len, moves[i].axis, moves[i].distance, 4);

  return len + formatWord(buf + len, size - len, 'F', feed, 1);
}
