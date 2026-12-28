#ifndef _BUTTON_ACTIONS_H
#define _BUTTON_ACTIONS_H

#include <stdint.h>

// What a button can do, chosen on the Buttons page. The numbers are what's stored, and buttons.js has the
// same ones, so never change one. The gaps were things this clock no longer does.
enum ButtonAction : uint8_t {
	NO_ACTION = 0,
	SHOW_TIME,
	SHOW_DATE,
	SHOW_WEATHER,
	NEXT_DISPLAY = 5,
	PREVIOUS_DISPLAY,
	CYCLE_ON_OFF,
	FILE_MENU,
	NEXT_FILE,
	PREVIOUS_FILE,
	START_SCREEN_SAVER,
	DISPLAYS_ON_OFF,
	BRIGHTER,
	DIMMER,
	LEDS_ON_OFF,
	NEXT_LED_PATTERN,
	NEXT_LED_COLOR,
	LEDS_BRIGHTER,
	LEDS_DIMMER,
	NEXT_DIGITS,
	NEXT_HOUR_FORMAT,
	NEXT_LEADING_ZERO,
	NEXT_DATE_FORMAT,
	NEXT_SCREEN_SAVER = 25,
	NEXT_MATRIX_COLOR,
	NEXT_UNITS,
	FETCH_WEATHER,
	SHOW_ADDRESS,
	NUM_BUTTON_ACTIONS
};

#endif
