#include "ConnectionLog.h"

#include <WiFi.h>
#include <esp_system.h>
#include <nvs.h>
#include <time.h>

namespace {
	enum Type : uint8_t { STARTED, WIFI_LOST, MQTT_LOST, NUM_TYPES };

	struct Entry {
		uint32_t time;		// UTC, 0 if the clock didn't know it
		uint32_t seconds;	// Until the connection was back, 0 if it hasn't been
		Type type;
		uint8_t reason;		// esp_reset_reason_t, wifi_err_reason_t or MQTT's
		int8_t signal;		// dBm, shortly before the connection was lost
		uint8_t unused;
	};

	const uint8_t maxEntries = 20;
	const uint8_t cantSendReason = 255;		// Not one of wifi_err_reason_t
	const time_t validTime = 1700000000;	// Any earlier and the clock hasn't been set
	const char *nvsName = "connections";

	// Wi-Fi's and MQTT's events, saving and the web UI are on different tasks
	portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
	Entry entries[maxEntries];
	uint8_t count = 0;
	bool changed = false;
	bool startUntimed = false;

	volatile bool enabled = true;
	bool connected[NUM_TYPES] = {};
	int8_t waiting[NUM_TYPES] = { -1, -1, -1 };	// The entry waiting for that connection to come back
	unsigned long lostAt[NUM_TYPES] = {};
	volatile bool stuck = false;
	volatile int8_t lastSignal = 0;

	uint32_t now() {
		time_t t = time(NULL);
		return t > validTime ? t : 0;
	}

	// With mux held
	void add(uint32_t time, Type type, uint8_t reason, int8_t signal) {
		waiting[type] = -1;
		if (!enabled) {
			return;
		}
		if (count == maxEntries) {
			memmove(entries, entries + 1, sizeof(Entry) * --count);
			for (int8_t &i : waiting) {
				i = max(i - 1, -1);
			}
		}
		if (type != STARTED) {
			waiting[type] = count;
		}
		entries[count++] = { time, 0, type, reason, signal, 0 };
		changed = true;
	}

	// With mux held
	void lost(uint32_t time, Type type, uint8_t reason) {
		if (connected[type]) {	// Each failed try to connect again comes here too
			connected[type] = false;
			lostAt[type] = millis();
			add(time, type, reason, lastSignal);
		}
	}

	// With mux held
	void back(Type type) {
		if (!connected[type]) {
			connected[type] = true;
			if (waiting[type] >= 0) {
				entries[waiting[type]].seconds = max(1UL, (millis() - lostAt[type]) / 1000);
				waiting[type] = -1;
				changed = true;
			}
		}
	}

	void onLost(WiFiEvent_t event, WiFiEventInfo_t info) {
		uint32_t time = now();

		portENTER_CRITICAL(&mux);
		lost(time, WIFI_LOST, stuck ? cantSendReason : info.wifi_sta_disconnected.reason);
		stuck = false;
		portEXIT_CRITICAL(&mux);
	}

	void onConnected(WiFiEvent_t event, WiFiEventInfo_t info) {
		portENTER_CRITICAL(&mux);
		back(WIFI_LOST);
		portEXIT_CRITICAL(&mux);
	}
}

void ConnectionLog::setEnabled(bool on) {
	enabled = on;
}

void ConnectionLog::begin() {
	nvs_handle_t nvs;
	size_t size = sizeof(entries);

	if (nvs_open(nvsName, NVS_READONLY, &nvs) == ESP_OK) {
		if (nvs_get_blob(nvs, "log", entries, &size) == ESP_OK && size % sizeof(Entry) == 0) {
			count = size / sizeof(Entry);
		}
		nvs_close(nvs);
	}

	uint32_t time = now();
	portENTER_CRITICAL(&mux);
	add(time, STARTED, esp_reset_reason(), 0);
	startUntimed = enabled && time == 0;
	portEXIT_CRITICAL(&mux);

	WiFi.onEvent(onLost, ARDUINO_EVENT_WIFI_STA_DISCONNECTED);
	WiFi.onEvent(onConnected, ARDUINO_EVENT_WIFI_STA_GOT_IP);
}

void ConnectionLog::loop() {
	static unsigned long lastRead = 0;

	if (enabled && connected[WIFI_LOST] && millis() - lastRead >= 5000) {
		lastRead = millis();
		int8_t rssi = WiFi.RSSI();
		if (rssi != 0) {
			lastSignal = rssi;
		}
	}
}

void ConnectionLog::save() {
	uint32_t time = now();

	portENTER_CRITICAL(&mux);
	if (startUntimed && time != 0) {	// The clock has got the time since
		startUntimed = false;
		for (uint8_t i = count; i-- > 0;) {
			if (entries[i].type == STARTED) {
				entries[i].time = time - millis() / 1000;
				changed = true;
				break;
			}
		}
	}
	bool save = changed;
	changed = false;
	Entry copy[maxEntries];
	size_t size = count * sizeof(Entry);
	memcpy(copy, entries, size);
	portEXIT_CRITICAL(&mux);

	nvs_handle_t nvs;
	if (save && nvs_open(nvsName, NVS_READWRITE, &nvs) == ESP_OK) {
		if (size > 0) {
			nvs_set_blob(nvs, "log", copy, size);
		} else {
			nvs_erase_key(nvs, "log");
		}
		nvs_commit(nvs);
		nvs_close(nvs);
	}
}

void ConnectionLog::cantSend() {
	stuck = true;
}

void ConnectionLog::mqttLost(uint8_t reason) {
	uint32_t time = now();
	bool wifi = WiFi.isConnected();

	portENTER_CRITICAL(&mux);
	if (wifi) {
		lost(time, MQTT_LOST, reason);
	} else {
		connected[MQTT_LOST] = false;	// Of course, and Wi-Fi has an entry already
	}
	portEXIT_CRITICAL(&mux);
}

void ConnectionLog::mqttConnected() {
	portENTER_CRITICAL(&mux);
	back(MQTT_LOST);
	portEXIT_CRITICAL(&mux);
}

void ConnectionLog::mqttStopped() {
	portENTER_CRITICAL(&mux);
	connected[MQTT_LOST] = false;
	portEXIT_CRITICAL(&mux);
}

void ConnectionLog::clear() {
	portENTER_CRITICAL(&mux);
	count = 0;
	for (int8_t &i : waiting) {
		i = -1;
	}
	startUntimed = false;
	changed = true;
	portEXIT_CRITICAL(&mux);
}

String ConnectionLog::toString() {
	portENTER_CRITICAL(&mux);
	Entry copy[maxEntries];
	uint8_t n = count;
	memcpy(copy, entries, n * sizeof(Entry));
	portEXIT_CRITICAL(&mux);

	String s;
	s.reserve(n * 32);
	for (uint8_t i = 0; i < n; i++) {
		char text[48];
		snprintf(text, sizeof(text), "%lu,%u,%u,%d,%lu;", (unsigned long)copy[i].time, copy[i].type, copy[i].reason, copy[i].signal, (unsigned long)copy[i].seconds);
		s += text;
	}
	return s;
}
