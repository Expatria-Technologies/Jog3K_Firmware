#include <initializer_list>

#include "Adafruit_NeoPixel.h"

#include "app_neopixels.h"

static Adafruit_NeoPixel pixels(NUMPIXELS, NEOPIXEL_PIN, NEO_GRB + NEO_KHZ800);

static constexpr uint32_t rgb(uint8_t r, uint8_t g, uint8_t b) {
  return (uint32_t)r << 16 | (uint32_t)g << 8 | b;
}

static const uint32_t OFF = 0;
static const uint32_t RED = rgb(255, 0, 0);
static const uint32_t GREEN = rgb(0, 255, 0);
static const uint32_t BLUE = rgb(0, 0, 255);
static const uint32_t YELLOW = rgb(255, 150, 0);
static const uint32_t VIOLET = rgb(138, 43, 226);

void init_neopixels() {
  pixels.begin();
  pixels.setBrightness(NEO_BRIGHTNESS);
  pixels.clear();
  pixels.show();
}

void show_single_led(Led led) {
  pixels.clear();
  pixels.setPixelColor(led, GREEN);
  pixels.show();
}

// Green at 100 %, towards red above and towards blue below.
static uint32_t overrideColor(int percent) {
  const int change = constrain(percent - 100, -100, 100) * 255 / 100;
  return change >= 0 ? rgb(change, 255 - change, 0) : rgb(0, 255 + change, -change);
}

static uint32_t jogColor(const machine_status_t &status) {
  if (!status.mpg_control)
    return OFF;
  if (status.machine_state == STATE_JOG)
    return YELLOW;
  if (status.machine_state != STATE_IDLE)
    return OFF;
  switch (status.jog_mode.mode) {
    case JOGMODE_FAST: return RED;
    case JOGMODE_SLOW: return GREEN;
    default: return BLUE;
  }
}

void update_neopixels(const machine_status_t &status) {
  const bool connected = status.machine_state != STATE_DISCONNECTED;
  const bool alarm = status.machine_state == STATE_ALARM;

  pixels.clear();

  if (connected) {
    pixels.setPixelColor(FEEDLED, overrideColor(status.feed_override));
    pixels.setPixelColor(SPINLED, overrideColor(status.spindle_override));
    pixels.setPixelColor(HOMELED, status.homed ? GREEN : rgb(200, 135, 0));
    pixels.setPixelColor(SPINDLELED, status.spindle_on ? rgb(255, 75, 0) : rgb(75, 255, 130));
    pixels.setPixelColor(COOLED, status.flood ? rgb(0, 100, 255) : rgb(0, 0, 100));
    pixels.setPixelColor(MISTLED, status.mist ? rgb(0, 100, 255) : rgb(0, 0, 100));
    pixels.setPixelColor(RUNLED, GREEN);
    pixels.setPixelColor(HOLDLED, YELLOW);
    pixels.setPixelColor(HALTLED, RED);

    if (alarm)
      for (Led led : { FEEDLED, SPINLED, HOMELED, SPINDLELED, COOLED, RUNLED, HOLDLED })
        pixels.setPixelColor(led, RED);

    const uint32_t jog = jogColor(status);
    for (Led led : { UPLED, DOWNLED, LEFTLED, RIGHTLED, RAISELED, LOWERLED })
      pixels.setPixelColor(led, jog);
  }

  pixels.setPixelColor(SYSLED, status.shifted       ? VIOLET
                               : !connected         ? YELLOW
                               : status.mpg_control ? BLUE
                               : alarm              ? RED
                                                    : GREEN);
  pixels.show();
}
