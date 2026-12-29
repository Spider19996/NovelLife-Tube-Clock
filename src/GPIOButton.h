/*
 * GPIOButton.h
 *
 *  Created on: May 10, 2019
 *      Author: mpand
 */

#ifndef LIBRARIES_NIXIEMISC_GPIOBUTTON_H_
#define LIBRARIES_NIXIEMISC_GPIOBUTTON_H_

#include "Button.h"

class GPIOButton: public Button {
public:
	// Low when it's pressed
	GPIOButton(int pin) : pin(pin) {
		pinMode(pin, INPUT_PULLUP);
	}

protected:
	virtual byte getPinValue();

	int pin;
};

#endif /* LIBRARIES_NIXIEMISC_GPIOBUTTON_H_ */
