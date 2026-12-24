#include <math.h>
#include <string.h>

// Included before our own headers and only here, see machine_status.h.
#define machine_coords_t parser_coords_t
#define machine_state_t parser_machine_state_t
#define jog_mode_t parser_jog_mode_t
extern "C" {
#include <parser.h>
}
#undef machine_coords_t
#undef machine_state_t
#undef jog_mode_t

#include "grbl_link.h"
#include "tx_queue.h"
#include "usb_link.h"

GrblLink grblLink;

static TxQueue tx;
static grbl_data_t *grbl;

// HAL functions for the parser, these replace its weak defaults.
extern "C" int16_t serial_getC(void) {
  return usbLinkRead();
}

extern "C" void serial_writeLn(const char *data) {
  tx.line(data);
}

extern "C" void serial_RxCancel(void) {
}

extern "C" uint32_t lcd_systicks(void) {
  return 0;  // only used by grblAwaitACK(), which blocks and is not used here
}

static machine_state_t mapState(system_state_t state) {
  switch (state) {
    case SystemState_Idle: return STATE_IDLE;
    case SystemState_Alarm:
    case SystemState_EStop: return STATE_ALARM;
    case SystemState_Homing: return STATE_HOMING;
    case SystemState_Cycle: return STATE_CYCLE;
    case SystemState_Hold:
    case SystemState_DoorOpen: return STATE_HOLD;
    case SystemState_Jog: return STATE_JOG;
    case SystemState_ToolChange: return STATE_TOOL_CHANGE;
    default: return STATE_OTHER;
  }
}

void GrblLink::begin() {
  grbl = setGrblReceiveCallback(onLine);
  current.machine_state = STATE_DISCONNECTED;
  current.feed_override = current.rapid_override = current.spindle_override = 100;
}

// Called by the parser for every line except ok, after it has been parsed.
void GrblLink::onLine(char *line) {
  grblLink.update(line[0] == '<');
}

void GrblLink::update(bool is_report) {
  if (grbl->changed.error && grbl->error)
    error = grbl->error;

  // The controller has restarted. It only reports the control and homing status when asked.
  if (grbl->changed.reset) {
    need_full = true;
    grbl->mpgMode = false;
  }

  grbl->changed.flags = 0;

  if (!is_report)
    return;

  last_report_ms = now;
  current.reports++;
  current.machine_state = mapState(grbl->grbl.state);
  current.machine_substate = grbl->grbl.substate;
  current.homed = grbl->homed;
  current.mpg_control = grbl->mpgMode;
  current.feed_override = grbl->override.feed_rate;
  current.rapid_override = grbl->override.rapid_rate;
  current.spindle_override = grbl->override.spindle_rpm;
  current.spindle_on = grbl->spindle.state.on;
  current.flood = grbl->coolant.flood;
  current.mist = grbl->coolant.mist;
  current.spindle_rpm = lroundf(grbl->spindle.rpm_actual > 0 ? grbl->spindle.rpm_actual : grbl->spindle.rpm_programmed);
  current.feed_rate = grbl->feed_rate;
  current.current_wcs = grbl->wcs;
  // The parser keeps the offset at 0 when the controller reports work positions.
  for (uint8_t i = 0; i < 4; i++)
    current.coordinate.values[i] = i < grbl->n_axis ? grbl->position.values[i] - grbl->offset.values[i] : 0;
}

void GrblLink::disconnect() {
  current.machine_state = STATE_DISCONNECTED;
  current.mpg_control = grbl->mpgMode = false;
  need_full = true;
  error = 0;
  tx.clear();
}

void GrblLink::poll(uint32_t now_ms) {
  now = now_ms;

  usbLinkTask();

  current.usb_state = usbLinkState();
  const bool usb = current.usb_state == USB_READY;
  if (usb != usb_connected) {
    usb_connected = usb;
    disconnect();
    last_request_ms = last_full_ms = now - 1000;
  }
  if (!usb)
    return;

  grblPollSerial();

  const uint32_t timeout = current.machine_state == STATE_CYCLE ? JOB_TIMEOUT_MS : TIMEOUT_MS;
  if (current.machine_state != STATE_DISCONNECTED && now - last_report_ms >= timeout)
    disconnect();

  if (now - last_request_ms >= POLL_MS) {
    last_request_ms = now;
    // Ask for everything once per connection, repeated until there is an answer.
    const bool full = (need_full || current.machine_state == STATE_DISCONNECTED) && now - last_full_ms >= 1000;
    if (full) {
      last_full_ms = now;
      need_full = false;
    }
    tx.realtime(full ? RT_STATUS_ALL : RT_STATUS);
  }

  tx.pump(usbLinkWrite);
}

uint8_t GrblLink::takeError() {
  const uint8_t code = error;
  error = 0;
  return code;
}

bool GrblLink::realtime(uint8_t c) {
  return tx.realtime(c);
}

bool GrblLink::line(const char *text) {
  return tx.line(text);
}

void GrblLink::purgeLines() {
  tx.purgeLines();
}
