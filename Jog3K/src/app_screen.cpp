#include <Arduino.h>
#include <SPI.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1351.h>
#include <Fonts/FreeMono12pt7b.h>
#include <Fonts/FreeMono9pt7b.h>
#include <Fonts/FreeMonoBold12pt7b.h>

#include "DisplayUtils.h"
#include "Roboto_Condensed_Light_8.h"
#include "app_screen.h"
#include "board.h"
#include "jog3k_icons.h"

#define BLACK 0x0000
#define BLUE 0x001F
#define RED 0xF800
#define GREEN 0x07E0
#define YELLOW 0xFFE0
#define WHITE 0xFFFF
#define ORANGE 0xFD20

// Layout, from top to bottom. Built-in font characters are 6 x 8 pixels.
static const int16_t SCREEN_WIDTH = 128;
static const int16_t SCREEN_HEIGHT = 128;
static const int16_t TOP_HEIGHT = 20;  // feed rate or jog step on the left, spindle speed on the right
static const int16_t TOP_WIDTH = 60;
static const int16_t RPM_X = 64;
static const int16_t AXES_Y = 24;
static const int16_t AXIS_PITCH = 20;
static const int16_t AXIS_LABEL_HEIGHT = 15;
static const int16_t STATE_Y = 82;     // coordinate system on the left, machine state on the right
static const int16_t STATE_HEIGHT = 14;
static const int16_t STATE_X = 50;
static const int16_t OVERRIDE_Y = 98;
static const int16_t SPINDLE_OVERRIDE_X = 84;
static const int16_t INFO_Y = 120;
static const uint8_t ICON_SIZE = 20;
static const size_t INFO_CHARS = SCREEN_WIDTH / 6;

enum View : uint8_t { VIEW_NONE, VIEW_MAIN, VIEW_ALARM, VIEW_HOMING };

static Adafruit_SSD1351 gfx(SCREEN_WIDTH, SCREEN_HEIGHT, &SPI, SPI_CSn_PIN, SCR_DC_PIN, SCR_RESET_PIN);

static DisplayNumber axis_display[NUMBER_OF_AXES] = { DisplayNumber(gfx), DisplayNumber(gfx), DisplayNumber(gfx) };
static DisplayNumber feed_display(gfx);
static DisplayNumber rpm_display(gfx);
static DisplayNumber feed_override_display(gfx);
static DisplayNumber spindle_override_display(gfx);

static machine_status_t drawn;
static View drawn_view = VIEW_NONE;

static void lcdTestPattern() {
  static const uint16_t colors[] = { RED, YELLOW, GREEN, 0x07FF, BLUE, 0xF81F, BLACK, WHITE };
  for (uint8_t c = 0; c < 8; c++)
    gfx.fillRect(0, SCREEN_HEIGHT * c / 8, SCREEN_WIDTH, SCREEN_HEIGHT / 8, colors[c]);
}

void init_screen() {
  SPI.setCS(SPI_CSn_PIN);
  SPI.setTX(SPI_TX_PIN);
  SPI.setSCK(SPI_CLK_PIN);
  gfx.begin();

  lcdTestPattern();
  delay(250);
  redraw_screen();
}

void redraw_screen() {
  gfx.fillScreen(BLACK);
  drawn_view = VIEW_NONE;
}

/// Prints one line in the built-in font over whatever was there before.
static void printLine(int16_t x, int16_t y, size_t chars, const char *text, uint16_t color = WHITE,
                      uint16_t background = BLACK) {
  char line[INFO_CHARS + 1];
  snprintf(line, sizeof(line), "%-*.*s", (int)chars, (int)chars, text);
  gfx.setFont();
  gfx.setTextSize(1);
  gfx.setTextColor(color, background);
  gfx.setCursor(x, y);
  gfx.print(line);
}

void draw_text(const char *text) {
  gfx.fillScreen(BLACK);
  printLine(0, 60, INFO_CHARS, text);
}

static const char *stateText(machine_state_t state) {
  switch (state) {
    case STATE_DISCONNECTED: return "Disconnected";
    case STATE_ALARM: return "ALARM";
    case STATE_CYCLE: return "RUN CYCLE";
    case STATE_HOLD: return "HOLD";
    case STATE_TOOL_CHANGE: return "TOOL CHANGE";
    case STATE_IDLE: return "IDLE";
    case STATE_HOMING: return "HOMING";
    case STATE_JOG: return "JOGGING";
    default: return "BUSY";
  }
}

static const uint16_t *feedIcon(const machine_status_t &status) {
  switch (status.machine_state) {
    case STATE_DISCONNECTED: return disconnected;
    case STATE_CYCLE: return playbutton;
    case STATE_HOLD: return pausebutton;
    case STATE_TOOL_CHANGE:
      if (!canJog(status))
        return stopbutton;
      // fall through
    case STATE_IDLE:
    case STATE_JOG:
      switch (status.jog_mode.mode) {
        case JOGMODE_FAST: return hare;
        case JOGMODE_SLOW: return turtle;
        default: return onestep;
      }
    default: return stopbutton;
  }
}

// Idle shows the selections without control as well.
static bool showsJog(const machine_status_t &status) {
  return status.machine_state == STATE_IDLE || status.machine_state == STATE_JOG || canJog(status);
}

static void drawFeed(const machine_status_t &status, bool all) {
  // The step or speed of the next jog while jogging is possible, otherwise the current feed rate.
  const bool jog = showsJog(status);
  const float value = jog ? status.jog_stepsize : status.feed_rate;
  const uint16_t *icon = feedIcon(status);
  // Up to 5 characters, with decimals for the slow jog speeds and the steps
  const uint8_t precision = !jog || value >= 1000 ? 0 : value >= 100 ? 1 : value >= 10 ? 2 : 3;

  static const uint16_t *drawn_icon;
  static uint8_t drawn_precision;
  const bool changed = all || icon != drawn_icon || precision != drawn_precision;
  if (changed) {
    gfx.fillRect(0, 0, TOP_WIDTH, TOP_HEIGHT, BLACK);
    feed_display.begin(&FreeMono9pt7b, 3, precision);
    feed_display.setPosition(TOP_WIDTH - feed_display.w(), 1);
    gfx.drawRGBBitmap(status.machine_state == STATE_DISCONNECTED ? -6 : -3, -2, icon, ICON_SIZE, ICON_SIZE);
    drawn_icon = icon;
    drawn_precision = precision;
  }
  feed_display.draw(value, changed);
}

static void drawRpm(const machine_status_t &status, bool all) {
  if (all) {
    rpm_display.begin(&FreeMono9pt7b, 3, 0);
    rpm_display.setPosition(SCREEN_WIDTH - rpm_display.w(), 1);
    gfx.drawRGBBitmap(RPM_X, -3, rpm_icon, ICON_SIZE, ICON_SIZE);
  }
  rpm_display.draw(status.spindle_rpm, all);
}

static void drawAxes(const machine_status_t &status, bool all) {
  for (uint8_t i = 0; i < NUMBER_OF_AXES; i++) {
    const int16_t y = AXES_Y + i * AXIS_PITCH;
    const bool selected = status.jog_axis == i;
    const uint16_t color = selected ? ORANGE : BLUE;
    const bool restyled =
      all || status.jog_axis != drawn.jog_axis || (selected && status.shifted != drawn.shifted);

    if (restyled) {
      axis_display[i].begin(&FreeMono12pt7b, 7, 3);
      axis_display[i].setPosition(SCREEN_WIDTH - axis_display[i].w(), y);
      gfx.fillRect(0, y, SCREEN_WIDTH, AXIS_LABEL_HEIGHT + 1, BLACK);
    }

    // Inverted while SL1 or SL2 is held
    const bool inverted = selected && status.shifted;
    axis_display[i].setBackgroundColour(inverted ? color : BLACK);
    axis_display[i].draw(status.coordinate.values[i], inverted ? BLACK : color, restyled);

    if (restyled) {
      const int16_t baseline = y + AXIS_LABEL_HEIGHT;
      gfx.setFont(&FreeMonoBold12pt7b);
      gfx.setTextSize(1);
      gfx.setTextColor(color);
      gfx.setCursor(0, baseline);
      gfx.print("XYZ"[i]);
      if (selected)
        gfx.fillTriangle(16, baseline, 23, baseline - 7, 16, baseline - 14, color);
      gfx.setFont();
    }
  }
}

static void drawState(const machine_status_t &status, bool all) {
  if (all || status.current_wcs != drawn.current_wcs) {
    gfx.fillRect(0, STATE_Y, STATE_X, STATE_HEIGHT, BLACK);
    gfx.setFont(&Arimo_Regular_12);
    gfx.setTextSize(1);
    gfx.setTextColor(WHITE);
    gfx.setCursor(0, STATE_Y + 12);
    if (status.current_wcs <= 5)
      gfx.printf("G%u", 54 + status.current_wcs);
    else
      gfx.printf("G59.%u", status.current_wcs - 5);
    gfx.setFont();
  }
  if (all || status.machine_state != drawn.machine_state)
    printLine(STATE_X, STATE_Y + 3, (SCREEN_WIDTH - STATE_X) / 6, stateText(status.machine_state));
}

static void drawOverrides(const machine_status_t &status, bool all) {
  if (all) {
    feed_override_display.begin(&FreeMono9pt7b, 1, 0);
    feed_override_display.setPosition(27, OVERRIDE_Y + 3);
    gfx.drawRGBBitmap(0, OVERRIDE_Y, runperson, ICON_SIZE, ICON_SIZE);

    spindle_override_display.begin(&FreeMono9pt7b, 1, 0);
    spindle_override_display.setPosition(SPINDLE_OVERRIDE_X + 11, OVERRIDE_Y + 3);
    gfx.drawRGBBitmap(SPINDLE_OVERRIDE_X - 14, OVERRIDE_Y, driller, ICON_SIZE, ICON_SIZE);
  }
  feed_override_display.draw(status.feed_override, all);
  spindle_override_display.draw(status.spindle_override, all);
}

static const char *usbText(usb_state_t state) {
  switch (state) {
    case USB_NO_DEVICE: return "USB: no bridge found";
    case USB_NO_ANSWER: return "No reply from grblHAL";
    case USB_NO_SIGNAL: return "USB: nothing from PC";
    case USB_NOT_READY: return "USB: setup unfinished";
    case USB_PORT_CLOSED: return "USB ok, port not open";
    default: return "Starting";
  }
}

// The bottom line shows messages from the controls, otherwise who has control. For a moment after a USB
// packet was sent again it shows the number of those instead, still in green with control.
static void drawInfo(const machine_status_t &status, bool all) {
  static char shown[INFO_CHARS + 1];
  static size_t shown_green = 0;
  static const char CONTROL[] = " CONTROL ";
  char text[INFO_CHARS + 1];
  size_t green = 0;  // characters

  if (status.message[0])
    snprintf(text, sizeof(text), "%s", status.message);
  else if (status.usb_state != USB_READY)
    snprintf(text, sizeof(text), "%s", usbText(status.usb_state));
  else if (status.machine_state == STATE_DISCONNECTED)
    snprintf(text, sizeof(text), "No reply from grblHAL");
  else if (status.show_resent) {
    snprintf(text, sizeof(text), " Resent %lu/%lu ", (unsigned long)status.packets_resent,
             (unsigned long)status.packets_sent);
    green = status.mpg_control ? strlen(text) : 0;
  } else {
    green = status.mpg_control ? sizeof(CONTROL) - 1 : 0;
    snprintf(text, sizeof(text), "%-10s Rapid %3u%%", green ? CONTROL : "No control", status.rapid_override);
  }

  if (all || green != shown_green || strcmp(text, shown)) {
    printLine(0, INFO_Y, INFO_CHARS, text);
    strcpy(shown, text);
    shown_green = green;
    text[green] = '\0';
    if (green)
      printLine(0, INFO_Y, green, text, BLACK, GREEN);
  }
}

static void drawAlarm(const machine_status_t &status, bool all) {
  if (!all && status.machine_substate == drawn.machine_substate)
    return;
  gfx.setFont();
  gfx.setTextSize(2);
  gfx.setTextColor(RED, BLACK);
  gfx.setCursor(0, 8);
  gfx.print("ALARM ");
  if (status.machine_substate)
    gfx.printf("%-3u", status.machine_substate);
  else
    gfx.print("   ");
  printLine(0, 40, INFO_CHARS, "To unlock:");
  printLine(0, 52, INFO_CHARS, "SL1 + Cycle start");
  printLine(0, 72, INFO_CHARS, "To home: Home");
}

void draw_screen(const machine_status_t &status) {
  const View view = status.machine_state == STATE_ALARM    ? VIEW_ALARM
                    : status.machine_state == STATE_HOMING ? VIEW_HOMING
                                                           : VIEW_MAIN;
  const bool all = view != drawn_view;
  if (all)
    gfx.fillScreen(BLACK);

  switch (view) {
    case VIEW_ALARM:
      drawAlarm(status, all);
      break;

    case VIEW_HOMING:
      if (all)
        printLine(0, 40, INFO_CHARS, "Homing");
      break;

    default:
      drawFeed(status, all);
      drawRpm(status, all);
      drawAxes(status, all);
      drawState(status, all);
      drawOverrides(status, all);
      break;
  }
  drawInfo(status, all);

  drawn = status;
  drawn_view = view;
}
