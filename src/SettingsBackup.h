#ifndef SETTINGS_BACKUP_H
#define SETTINGS_BACKUP_H

#include <Arduino.h>

class AsyncWebServer;

// The Backup page's backup and restore of the settings as a JSON file, see SettingsBackup.cpp
namespace SettingsBackup {
	// Answers /settings.json
	void begin(AsyncWebServer &server);

	// Whether text only has characters that every font, form and JSON file can take
	bool isPrintable(const String &text);

	// Whether a network can have it. A network without one is up to the caller.
	bool validWiFiPassword(const String &password);

	// The file sets, "faces" and "weather", whose choice a restore changed. They were only
	// saved, so the clock unpacks them when it starts. Forgets them once asked.
	String takeChangedFileSets();
}

#endif
