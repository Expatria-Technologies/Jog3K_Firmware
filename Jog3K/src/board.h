#ifndef BOARD_H_
#define BOARD_H_

// Pins and LEDs of the Jog3K controller, schematic rev A3.

// Debug output. Transmit only, GPIO 1 is the down button.
#define DEBUG_TX_PIN 0

// Buttons, active low
#define HALTBUTTON 13
#define HOLDBUTTON 12
#define RUNBUTTON 14
#define SPINDLEBUTTON 6
#define MISTBUTTON 11
#define FLOODBUTTON 15
#define HOMEBUTTON 28
#define SPINOVER_RESET 27
#define FEEDOVER_RESET 10
#define UPBUTTON 2
#define DOWNBUTTON 1
#define LEFTBUTTON 29
#define RIGHTBUTTON 3
#define RAISEBUTTON 5
#define LOWERBUTTON 4
#define JOG_SELECT 24
#define JOG_SELECT2 7

// Encoders. The wheel uses two consecutive pins.
#define WHEEL_PIN 22
#define FEED_DATA_PIN 9
#define FEED_CLK_PIN 8
#define SPINDLE_DATA_PIN 26
#define SPINDLE_CLK_PIN 25

// Display
#define SPI_TX_PIN 19
#define SPI_CLK_PIN 18
#define SPI_CSn_PIN 17
#define SCR_DC_PIN 16
#define SCR_RESET_PIN 20

// Neopixels, in the order of the chain
#define NEOPIXEL_PIN 21
#define NEO_BRIGHTNESS 10

enum Led {
  SYSLED,
  UPLED,
  LEFTLED,
  DOWNLED,
  LOWERLED,
  RIGHTLED,
  RAISELED,
  SPINLED,     // spindle override
  SPINDLELED,
  MISTLED,
  HOLDLED,
  HALTLED,
  RUNLED,
  COOLED,      // flood
  HOMELED,
  FEEDLED,     // feed override
  NUMPIXELS
};

#endif
