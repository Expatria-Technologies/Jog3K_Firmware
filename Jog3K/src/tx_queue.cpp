#include <string.h>

#include "tx_queue.h"

bool TxQueue::realtime(uint8_t c) {
  if (rt_count == NUM_REALTIME)
    return false;

  rt[(rt_tail + rt_count++) % NUM_REALTIME] = c;
  return true;
}

bool TxQueue::line(const char *text) {
  size_t len = strlen(text);

  if (line_count == NUM_LINES || len + 2 > MAX_LINE)
    return false;

  char *slot = lines[(line_tail + line_count++) % NUM_LINES];
  memcpy(slot, text, len);
  slot[len] = '\n';
  slot[len + 1] = '\0';
  return true;
}

void TxQueue::purgeLines() {
  if (line_count)
    line_count = sent ? 1 : 0;
  unanswered = 0;
}

void TxQueue::clear() {
  rt_count = line_count = sent = 0;
  unanswered = 0;
}

void TxQueue::pump(writer_t write) {
  while (rt_count) {
    if (write(&rt[rt_tail], 1) != 1)
      return;
    rt_tail = (rt_tail + 1) % NUM_REALTIME;
    rt_count--;
  }

  // A started line is always completed
  while (line_count && (sent || unanswered < MAX_UNANSWERED)) {
    const char *text = &lines[line_tail][sent];
    size_t len = strlen(text), n = write((const uint8_t *)text, len);

    sent += n;
    if (n < len)
      return;
    sent = 0;
    unanswered++;
    line_tail = (line_tail + 1) % NUM_LINES;
    line_count--;
  }
}
