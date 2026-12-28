#ifndef CONNECTIONLOG_H_
#define CONNECTIONLOG_H_

#include <Arduino.h>

/*
 * Remembers the last times the clock started or lost Wi-Fi or the MQTT broker, and why, for the web UI's Network page.
 * It's kept in flash, so it's still there after the clock has been unplugged.
 */
namespace ConnectionLog {
	void setEnabled(bool on);	// Off, it adds and saves nothing. Before begin().
	void begin();		// Before Wi-Fi starts
	void loop();		// Every so often, from one task
	void save();		// If there's anything new. Needs about 1.5K of stack.
	void cantSend();	// The clock is about to reconnect because of this, see WiFiWatchdog.h
	void mqttLost(uint8_t reason);	// Each failed try to connect again may come here too
	void mqttConnected();
	void mqttStopped();	// It's about to disconnect on purpose, which isn't worth an entry
	void clear();		// For good, once save() has run
	String toString();	// Oldest first: "time,type,reason,signal,seconds;", see network.html
}

#endif /* CONNECTIONLOG_H_ */
