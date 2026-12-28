/*
 * Author: Aljaz Ogrin
 * Project: Alternative firmware for EleksTube IPS clock
 * Hardware: ESP32
 * File description: Hardware Global configuration for the complete project
 * Should only need editing for a new version of the clock
 * User defines are located in "USER_DEFINES.h"
 */

#ifndef GLOBAL_DEFINES_H_
#define GLOBAL_DEFINES_H_

#include <stdint.h>
#include <Arduino.h>

// ************ Hardware definitions *********************

// Common indexing scheme, used to identify the digit
#define NUM_DIGITS   (6)
  #define SECONDS_ONES (0)
  #define SECONDS_TENS (1)
  #define MINUTES_ONES (2)
  #define MINUTES_TENS (3)
  #define HOURS_ONES   (4)
  #define HOURS_TENS   (5)

#define SECONDS_ONES_MAP (0x01 << SECONDS_ONES)
#define SECONDS_TENS_MAP (0x01 << SECONDS_TENS)
#define MINUTES_ONES_MAP (0x01 << MINUTES_ONES)
#define MINUTES_TENS_MAP (0x01 << MINUTES_TENS)
#define HOURS_ONES_MAP   (0x01 << HOURS_ONES)
#define HOURS_TENS_MAP   (0x01 << HOURS_TENS)

  // WS2812 (or compatible) LEDs on the back of the display modules.
  #define BACKLIGHTS_PIN (12)

  // Buttons, active low, one under each tube, from left to right
  #define BUTTON_TIME_PIN (2)
  #define BUTTON_DATE_PIN (27)
  #define BUTTON_LEFT_PIN (33)
  #define BUTTON_MODE_PIN (32)
  #define BUTTON_RIGHT_PIN (35)
  #define BUTTON_POWER_PIN (34)

  // I2C to RX8025T RTC.
  #define RX8025T_SCL_PIN (21)
  #define RX8025T_SDA_PIN (22)

  // Chip Select shift register, to select the display
  #define CSSR_DATA_PIN (14)
  #define CSSR_CLOCK_PIN (13)
  #define CSSR_LATCH_PIN (15)

#endif /* GLOBAL_DEFINES_H_ */
