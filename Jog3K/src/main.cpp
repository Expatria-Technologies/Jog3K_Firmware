#include <Arduino.h>
#include <pico/mutex.h>

#include "app_neopixels.h"
#include "app_screen.h"
#include "board.h"
#include "controls.h"
#include "grbl_link.h"
#include "inputs.h"
#include "restart.h"
#include "usb_link.h"

// Core 0 handles USB, the messages and all inputs. Core 1 only draws the display and the LEDs, so
// slow drawing never delays a jog or halt.

static const uint32_t CONTROLS_MS = 10;
static const uint32_t DISPLAY_MS = 50;
static const uint32_t LED_TEST_MS = 500;
static const uint32_t WATCHDOG_MS = 2000;

static Controls controls(grblLink);

auto_init_mutex(display_mutex);
static machine_status_t display_status = {};  // shared between the cores, guarded by display_mutex
static volatile bool inputs_ready = false;

void setup() {
  Serial1.setTX(DEBUG_TX_PIN);
  Serial1.setRX(UART_PIN_NOT_DEFINED);
  Serial1.begin(115200);
  Serial1.println("Jog3K serial debug");

  char fault[sizeof(machine_status_t::message)];
  if (restartedByFault(fault, sizeof(fault))) {
    Serial1.println(fault);
    controls.announce(fault);
  }

  init_inputs();
  grblLink.begin();
  usbLinkBegin();
  inputs_ready = true;
  rp2040.wdt_begin(WATCHDOG_MS);
}

void loop() {
  static PendantInput input = {};
  static uint32_t last_ms = 0;

  rp2040.wdt_reset();
  grblLink.poll(millis());

  const uint32_t now = millis();
  if (now - last_ms < CONTROLS_MS)
    return;
  last_ms = now;

  read_inputs(input);

  if (const uint8_t code = grblLink.takeError()) {
    Serial1.printf("error:%u\n", code);
    controls.onError(code);
  }
  controls.poll(now, input, grblLink.status());

  machine_status_t status = grblLink.status();
  controls.describe(status);
  mutex_enter_blocking(&display_mutex);
  display_status = status;
  mutex_exit(&display_mutex);
}

// Lights the LEDs one by one with their names on the display, to check the order of the chain.
static void ledTest() {
  static const char *const name[] = { "SYS", "UP", "LEFT", "DOWN", "LOWER", "RIGHT", "RAISE", "SPINDLE OVERRIDE",
    "SPINDLE", "MIST", "HOLD", "HALT", "RUN", "FLOOD", "HOME", "FEED OVERRIDE" };
  static_assert(sizeof(name) / sizeof(name[0]) == NUMPIXELS, "one name for each LED");

  for (uint8_t i = 0; i < NUMPIXELS; i++) {
    char text[24];
    snprintf(text, sizeof(text), "%u %s", i, name[i]);
    draw_text(text);
    show_single_led((Led)i);
    delay(LED_TEST_MS);
  }
  redraw_screen();
}

void setup1() {
  while (!inputs_ready)
    delay(1);
  init_screen();
  init_neopixels();
  if (!digitalRead(JOG_SELECT))
    ledTest();
}

void loop1() {
  mutex_enter_blocking(&display_mutex);
  const machine_status_t status = display_status;
  mutex_exit(&display_mutex);

  draw_screen(status);
  update_neopixels(status);
  delay(DISPLAY_MS);
}
