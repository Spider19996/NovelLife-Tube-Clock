/*
 * Uptime.h
 *
 *  Created on: Nov 27, 2019
 *      Author: mpand
 */

#ifndef LIBRARIES_NIXIEMISC_UPTIME_H_
#define LIBRARIES_NIXIEMISC_UPTIME_H_

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

class Uptime {
public:
	Uptime() {
		utMutex = xSemaphoreCreateMutex();
	}
	char *uptime();
	void loop();

private:
	SemaphoreHandle_t utMutex;
	unsigned long long rollover = 0;
	unsigned long lastMillis;
	char _return[32];
};

#endif /* LIBRARIES_NIXIEMISC_UPTIME_H_ */
