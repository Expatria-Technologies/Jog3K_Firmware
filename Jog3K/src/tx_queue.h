#ifndef TX_QUEUE_H_
#define TX_QUEUE_H_

#include <stddef.h>
#include <stdint.h>

/**
 * Outgoing grblHAL traffic. Real-time bytes overtake queued lines, as grblHAL picks them out of
 * the stream wherever they appear, so HALT and jog cancel never wait behind a full line queue.
 *
 * That only holds while grblHAL keeps reading. When its planner and input buffer are full it stops,
 * and a jog cancel then waits behind all lines sent before it. So only a few lines are sent ahead of
 * their ok or error, the others stay here where purgeLines() can still drop them.
 */
class TxQueue {
public:
  static const size_t MAX_LINE = 64;   // including the newline
  static const size_t NUM_LINES = 40;  // one full STEP queue (32 clicks) and some spare
  static const size_t NUM_REALTIME = 64;
  static const uint8_t MAX_UNANSWERED = 8;  // together far less than the 1 KB input buffer of grblHAL

  typedef size_t (*writer_t)(const uint8_t *data, size_t len);

  /// Queues a single real-time byte, returns false if the queue is full.
  bool realtime(uint8_t c);

  /// Queues a line without its newline, returns false if it is too long or the queue is full.
  bool line(const char *text);

  /// Call for each ok or error from grblHAL.
  void answered() { if (unanswered) unanswered--; }

  /// Stops waiting for answers that will not come.
  void forgetUnanswered() { unanswered = 0; }

  uint8_t numUnanswered() const { return unanswered; }

  /// Drops the lines that have not been started. A partly sent line is completed. Call it with a jog
  /// cancel or reset: grblHAL then drops its input too, so the lines sent are not waited for.
  void purgeLines();

  /// Drops everything, for use when the link goes down.
  void clear();

  /// Hands over as much as the writer accepts.
  void pump(writer_t write);

  bool empty() const { return rt_count == 0 && line_count == 0; }

private:
  uint8_t rt[NUM_REALTIME];
  size_t rt_tail = 0, rt_count = 0;
  char lines[NUM_LINES][MAX_LINE];
  size_t line_tail = 0, line_count = 0, sent = 0;
  uint8_t unanswered = 0;
};

#endif
