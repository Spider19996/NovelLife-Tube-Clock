#ifndef CONNECTIONLOG_H_
#define CONNECTIONLOG_H_

#include <Arduino.h>

/*
 * Remembers the last times the clock started or lost Wi-Fi, and why, for the web UI's Info page.
 * It's kept in flash, so it's still there after the clock has been unplugged.
 */
namespace ConnectionLog {
	void setEnabled(bool on);	// Off, it adds and saves nothing. Before begin().
	void begin();		// Before Wi-Fi starts
	void loop();		// Every so often, from one task
	void save();		// If there's anything new. Needs about 1.5K of stack.
	void cantSend();	// The clock is about to reconnect because of this, see WiFiWatchdog.h
	String toString();	// Oldest first: "time,type,reason,signal,seconds;", see info.html
}

#endif /* CONNECTIONLOG_H_ */
