/*
 * Each request is a line, at 115200 baud, and so is its answer:
 *
 * wifi?                          wifi: connected <IP address>, or wifi: not connected
 * wifi<tab>name<tab>password     wifi: saved, or wifi: refused
 *
 * The Wi-Fi driver keeps the network, as the Wi-Fi manager made Wi-Fi persistent. Then the clock restarts,
 * to join it. The password is never sent back.
 */
#include <Arduino.h>
#include <WiFi.h>
#include <EEPROMConfig.h>

#include "SettingsBackup.h"
#include "USBSetup.h"

extern EEPROMConfig config;

static void handle(char *line) {
	if (strcmp(line, "wifi?") == 0) {
		Serial.println(WiFi.isConnected() ? "wifi: connected " + WiFi.localIP().toString() : String("wifi: not connected"));
		return;
	}

	if (strncmp(line, "wifi\t", 5) != 0) {
		return;
	}

	char *name = line + 5;
	char *password = strchr(name, '\t');
	if (password != NULL) {
		*password++ = 0;
	}
	if (password == NULL || *name == 0 || strlen(name) > 32
			|| (*password != 0 && !SettingsBackup::validWiFiPassword(password))) {	// Empty for an open network
		Serial.println("wifi: refused");
		return;
	}

	WiFi.begin(name, password, 0, NULL, false);	// Only saves it
	config.commit();
	Serial.println("wifi: saved");
	Serial.flush();
	ESP.restart();
}

void USBSetup::loop() {
	static char line[128];	// The longest request has 102 characters
	static uint8_t length = 0;

	while (Serial.available() > 0) {
		char c = Serial.read();
		if (c != '\n') {
			if (length < sizeof(line)) {
				line[length++] = c;
			}
			continue;
		}

		if (length < sizeof(line)) {	// Or it didn't fit
			line[length] = 0;
			handle(line);
		}
		memset(line, 0, sizeof(line));	// It can have a password
		length = 0;
	}
}
