#ifndef GRBL_LINK_H_
#define GRBL_LINK_H_

#include <stdint.h>

#include "controls.h"
#include "machine_status.h"

/// The message connection to grblHAL: polls for status reports, runs the parser and queues output.
/// There is one parser, so there can only be one link.
class GrblLink : public GrblPort {
public:
  // A report is only requested when none has arrived for this long, whoever asked for it.
  static const uint32_t POLL_MS = 300;
  static const uint32_t FAST_POLL_MS = 100;      // the same with control and in a tool change
  static const uint32_t KEEPALIVE_MS = 1000;     // always sent, the S3 bridge drops a pendant that is silent for 3 s
  static const uint32_t TIMEOUT_MS = 3000;       // without a report the pendant is disconnected
  static const uint32_t JOB_TIMEOUT_MS = 30000;  // the same while a job is running

  static const uint32_t SHOW_RESENT_MS = 10000;  // the display shows the count this long after a resend

  static const uint32_t ANSWER_TIMEOUT_MS = 500;  // wait for ok while the machine is idle

  void begin();

  /// Call continuously.
  void poll(uint32_t now_ms);

  /// machine_state is STATE_DISCONNECTED while there are no reports.
  const machine_status_t &status() const { return current; }

  /// Returns the last error:<code> once, or 0.
  uint8_t takeError();

  bool realtime(uint8_t c) override;
  bool line(const char *text) override;
  void purgeLines() override;

private:
  static void onLine(char *line);
  void update(bool is_report);
  void disconnect();

  machine_status_t current = {};
  uint32_t now = 0;
  uint32_t last_request_ms = 0;
  uint32_t last_full_ms = 0;
  uint32_t last_report_ms = 0;
  uint32_t last_answer_ms = 0;
  uint32_t last_resent_ms = 0;
  uint8_t last_unanswered = 0;
  bool usb_connected = false;
  bool need_full = true;
  uint8_t error = 0;
};

extern GrblLink grblLink;

#endif
