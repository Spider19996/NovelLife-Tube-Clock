#include <IPAddress.h>
#include <WiFi.h>
#include <AsyncWiFiManager.h>
#include <ArduinoJson.h>
#include <ConfigItem.h>
#include <EEPROMConfig.h>
#include <LittleFS.h>

#include "ConnectionLog.h"
#include "ScreenSaver.h"
#include "Backlights.h"
#include "DigitalRainAnimation.h"
#include "mqttBroker.h"
#include "IPSClock.h"

extern AsyncWiFiManager *wifiManager;
extern CompositeConfigItem rootConfig;
extern EEPROMConfig config;
extern ScreenSaver *screenSaver;
extern IPSClock *ipsClock;
extern bool matrixShowing();
extern void broadcastUpdate(const BaseConfigItem&);
extern void broadcastUpdate(String msg);
extern void filesChanged(const String &dir, const String &name, bool uploaded);
extern void requestMqttPublish();
extern void fsChanged();
extern size_t fsFreeBytes();
extern void requestMqttDiscovery();
extern IRAMPtrArray<const char*> manifest;
extern SemaphoreHandle_t memMutex;

IRAMPtrArray<const char*> MQTTBroker::displayStates {
    "Time",
    "Date",
    "Weather",
    "Slideshow",
    0
};

// Select options, indexed by the config item's value. "" is a value that can't be selected.
// Values match Backlights::patterns. 'Test' isn't offered by the web UI either.
static const char *const ledPatterns[] = { "Dark", "", "Constant", "Rainbow", "Pulse", "Breath", "Aurora", 0 };
// Values match IPSClock::Dimming
static const char *const offHoursModes[] = { "Blank", "Dim", "Matrix", 0 };
// Values match IPSClock::Display
static const char *const digitCounts[] = { "Six", "Four AM/PM", "Four + Weather", "Four + Picture", 0 };
// Values match IPSClock::DateFormat
static const char *const dateFormats[] = { "DD-MM-YY", "MM-DD-YY", "YY-MM-DD", 0 };
static const char *const weatherDateFormats[] = { "DD-MM-YY", "MM-DD-YY", "YY-MM-DD", "DD.MM.YY", "Same as the clock", 0 };
// Values match Weather::TextStyle
static const char *const weatherTexts[] = { "Weather Color", "Readable", "White", 0 };
// Values match IPSClock::FaceTint
static const char *const faceTints[] = { "Original", "One Color", "Rainbow", "Random", 0 };
// The web UI's choices
static const char *const weatherUnits[] = { "Imperial", "Metric", 0 };

// A TEXT_SELECT item holds the option in lower case rather than its index, e.g. "metric" for "Metric".
// A COORDINATE item holds degrees as text.
enum SettingType { NUMBER, SELECT, SWITCH, TEXT_SELECT, COORDINATE };

// A config item that Home Assistant shows as an entity, and that can be set with ~/set/<item name>
struct Setting {
    SettingType type;
    const char *item;       // Also the entity's object id
    const char *group;      // The config group the item is in, see configSetRoot in main.cpp
    const char *name;
    const char *icon;
    MQTTBroker::EntityGroup entity;
    int min;                // Numbers only, the same range as the web UI
    int max;
    const char *unit;
    const char *const *options;     // Selects only
};

// Home Assistant lists entities by name, so the names of those that belong together start the same.
// Const so it lives in flash, DRAM is full
static const Setting settings[] = {
    { SELECT, "led_pattern", "leds", "LED Pattern", 0, MQTTBroker::NO_ENTITY, 0, 0, 0, ledPatterns },
    // Used by the Constant, Pulse and Breath patterns. Rainbow and Aurora cycle through the hues.
    { NUMBER, "led_hue", "leds", "LED Hue", 0, MQTTBroker::NO_ENTITY, 0, 255 },
    { NUMBER, "led_saturation", "leds", "LED Saturation", 0, MQTTBroker::NO_ENTITY, 0, 255 },
    { NUMBER, "led_value", "leds", "LED Brightness", 0, MQTTBroker::NO_ENTITY, 0, 255 },
    // Used by the Rainbow, Pulse, Breath and Aurora patterns
    { NUMBER, "breath_per_min", "leds", "LEDs Speed", "mdi:speedometer", MQTTBroker::ANIMATIONS, 1, 20 },
    // Used by the Aurora pattern
    { NUMBER, "hue_per_led", "leds", "LEDs Colors Per LED", "mdi:gradient-horizontal", MQTTBroker::ANIMATIONS, 1, 10 },

    // Minutes, 0 is never
    { NUMBER, "screen_saver_delay", "matrix", "Screen Saver Delay", "mdi:timer-sand", MQTTBroker::DISPLAYS, 0, 120 },

    // The matrix animation, shown by the screen saver and outside the display hours
    { NUMBER, "matrix_hue", "matrix", "Matrix Hue", 0, MQTTBroker::NO_ENTITY, 0, 255 },
    { NUMBER, "matrix_saturation", "matrix", "Matrix Saturation", 0, MQTTBroker::NO_ENTITY, 0, 255 },
    { NUMBER, "matrix_value", "matrix", "Matrix Brightness", 0, MQTTBroker::NO_ENTITY, 0, 255 },
    { SWITCH, "matrix_hue_cycling", "matrix", "Matrix Hue Cycling", 0, MQTTBroker::NO_ENTITY },
    { NUMBER, "matrix_hue_cycle_time", "matrix", "Matrix Color Cycle Time", "mdi:timer-outline", MQTTBroker::ANIMATIONS, 12, 1200, "s" },
    { NUMBER, "matrix_speed", "matrix", "Matrix Speed", "mdi:speedometer", MQTTBroker::ANIMATIONS, 1, 50, "fps" },

    // Display hours, and what the clock shows outside them. On == off means always on.
    { NUMBER, "display_on", "clock", "Display On Hour", "mdi:clock-start", MQTTBroker::DISPLAYS, 0, 24, "h" },
    { NUMBER, "display_off", "clock", "Display Off Hour", "mdi:clock-end", MQTTBroker::DISPLAYS, 0, 24, "h" },
    { SELECT, "dimming", "clock", "Display Off State", "mdi:weather-night", MQTTBroker::DISPLAYS, 0, 0, 0, offHoursModes },

    { SWITCH, "hour_format", "clock", "Clock 12 Hour Format", "mdi:clock-time-twelve-outline", MQTTBroker::CLOCK_FORMAT },
    { SWITCH, "leading_zero", "clock", "Clock Leading Zero", "mdi:numeric-0-box-outline", MQTTBroker::CLOCK_FORMAT },
    { SELECT, "four_digit_display", "clock", "Clock Number of Digits", "mdi:numeric", MQTTBroker::CLOCK_FORMAT, 0, 0, 0, digitCounts },
    { SELECT, "date_format", "clock", "Clock Date Format", "mdi:calendar", MQTTBroker::CLOCK_FORMAT, 0, 0, 0, dateFormats },
    { SELECT, "face_tint", "face_color", "Clock Face Color", 0, MQTTBroker::NO_ENTITY, 0, 0, 0, faceTints },
    { NUMBER, "face_hue", "face_color", "Clock Face Hue", 0, MQTTBroker::NO_ENTITY, 0, 255 },
    { NUMBER, "face_saturation", "face_color", "Clock Face Saturation", 0, MQTTBroker::NO_ENTITY, 0, 255 },
    { NUMBER, "face_value", "face_color", "Clock Face Brightness", 0, MQTTBroker::NO_ENTITY, 0, 255 },
    // Seconds on each of time, date and weather, 0 stays on one
    { NUMBER, "display_cycle", "cycle", "Display Cycle Time", "mdi:autorenew", MQTTBroker::DISPLAYS, 0, 240, "s" },

    // The color of monochrome weather icons
    { NUMBER, "weather_hue", "weather", "Weather Hue", 0, MQTTBroker::NO_ENTITY, 0, 255 },
    { NUMBER, "weather_saturation", "weather", "Weather Saturation", 0, MQTTBroker::NO_ENTITY, 0, 255 },
    { NUMBER, "weather_value", "weather", "Weather Brightness", 0, MQTTBroker::NO_ENTITY, 0, 255 },

    { SELECT, "weather_date_format", "weather_style", "Weather Date Format", "mdi:calendar", MQTTBroker::WEATHER, 0, 0, 0, weatherDateFormats },
    { SELECT, "weather_text", "weather_style", "Weather Text", "mdi:format-color-text", MQTTBroker::WEATHER, 0, 0, 0, weatherTexts },

    // Changing these fetches the weather again. The API key has no entity because it would have to be published.
    { TEXT_SELECT, "units", "weather", "Weather Units", "mdi:thermometer", MQTTBroker::WEATHER, 0, 0, 0, weatherUnits },
    { COORDINATE, "weather_latitude", "weather", "Weather Latitude", 0, MQTTBroker::NO_ENTITY, -90, 90, "°" },
    { COORDINATE, "weather_longitude", "weather", "Weather Longitude", 0, MQTTBroker::NO_ENTITY, -180, 180, "°" }
};

// The directories under /ips whose files can be managed over MQTT, and the config item that selects one of them
struct FileSet {
    const char *dir;
    const char *item;
    const char *name;
    const char *icon;
    MQTTBroker::EntityGroup entity;
};

static const FileSet fileSets[] = {
    { "faces", "clock_face", "Clock Face", "mdi:clock-digital", MQTTBroker::CLOCK_LIGHT },
    { "weather", "weather_icons", "Weather Icons", "mdi:weather-partly-cloudy", MQTTBroker::PICTURES },
    { "slides", "slide_show", "Slide Show", "mdi:image-multiple", MQTTBroker::PICTURES }
};

// Uploads are written here first so a failed upload doesn't destroy the file it was replacing
static const char *const uploadTempFile = "/ips/upload.tmp";

// The last of the Clock light's effects, which are the face's colors otherwise. A light has no button to put it on.
static const char *const restartEffect = "Restart";

static const FileSet *findFileSet(const String &dir) {
    for (const FileSet &fileSet : fileSets) {
        if (dir == fileSet.dir) {
            return &fileSet;
        }
    }

    return 0;
}

// Reads a light's "hue,saturation" from Home Assistant, such as "120.5,80", as sscanf's "%f,%f" did. sscanf
// would bring in 10 KB of the C library that only it uses, to read floats. strtod is in the firmware anyway.
static bool readHueSaturation(const char *message, float &hue, float &saturation) {
    char *end;
    hue = strtod(message, &end);
    if (end == message || *end != ',') {
        return false;
    }

    const char *rest = end + 1;
    saturation = strtod(rest, &end);
    return end != rest;
}

BooleanConfigItem *MQTTBroker::getEntityGroups() {
    // In the order of EntityGroup. Few are on by default, to keep Home Assistant's list short.
    static BooleanConfigItem *const groups = new BooleanConfigItem[NUM_ENTITY_GROUPS] {
        { "ha_clock", true }, { "ha_content", true }, { "ha_leds", true }, { "ha_matrix", true }, { "ha_pictures", false },
        { "ha_clock_format", false }, { "ha_displays", false }, { "ha_animations", false }, { "ha_weather", false }
    };

    return groups;
}

static bool isShown(MQTTBroker::EntityGroup group) {
    return group < MQTTBroker::NUM_ENTITY_GROUPS && MQTTBroker::getEntityGroups()[group].value;
}

MQTTBroker::MQTTBroker() {
    // AsyncMqttClient adds callbacks to a list rather than replacing them, so only do this once
    client.onConnect([this](bool sessionPresent) { this->onConnect(sessionPresent); });
#ifdef ASYNC_MQTT_HA_CLIENT
    client.onDisconnect([this](AsyncMqttClientDisconnectReason reason) { this->onDisconnect(reason); });
    client.onMessage([this](char* topic, char* payload, AsyncMqttClientMessageProperties properties, size_t length, size_t index, size_t total_length) {
        this->onMessage(topic, payload, properties, length, index, total_length); });
#else
    client.onDisconnect([this](espMqttClientTypes::DisconnectReason reason) { this->onDisconnect(reason); });
    client.onMessage([this](const espMqttClientTypes::MessageProperties& properties, const char* topic, const uint8_t*  payload, size_t length, size_t index, size_t total_length) {
        this->onMessage(properties, topic, payload, length, index, total_length); });
#endif
}

void MQTTBroker::onConnect(bool sessionPresent)
{
	reconnect = false;
	problem = 0;
	ConnectionLog::mqttConnected();
	broadcastStatus();
//	Serial.println("Connected to MQTT");
    char topic[64];

    client.subscribe("homeassistant/status", 2);

    strcpy(topic, home);
    strcat(topic, "/set/#");
    client.subscribe(topic, 0);

    strcpy(topic, home);
    strcat(topic, "/files/+/+/+");
    client.subscribe(topic, 0);

    // Discovery needs a lot of memory so let the clock task do it, see sendHADiscoveryMessage()
    requestMqttDiscovery();
}

#ifdef ASYNC_MQTT_HA_CLIENT
void MQTTBroker::onDisconnect(AsyncMqttClientDisconnectReason reason)
#else
void MQTTBroker::onDisconnect(espMqttClientTypes::DisconnectReason reason)
#endif
{
//	Serial.printf("Disconnected from MQTT: %u\n", static_cast<uint8_t>(reason));

    reconnect = true;
    lastReconnect = millis();
    ConnectionLog::mqttLost(static_cast<uint8_t>(reason));

    // The numbers are the MQTT standard's, whichever client it is
    const char *why = "no answer from the broker";
    switch (static_cast<uint8_t>(reason)) {
        case 1: case 2: why = "refused by the broker"; break;
        case 3: why = "the broker isn't available"; break;
        case 4: case 5: why = "wrong user or password"; break;
    }
    if (problem != why) {   // It tries again every 2 seconds, so only say so once
        problem = why;
        broadcastStatus();
    }

    if (uploadFile) {
        // The connection dropped part way through an upload
        uploadFile.close();
        LittleFS.remove(uploadTempFile);
        fsChanged();
    }
}

#ifdef ASYNC_MQTT_HA_CLIENT
void MQTTBroker::onMessage(char* topic, char* payload, AsyncMqttClientMessageProperties properties, size_t length, size_t index, size_t total_length)
#else
void MQTTBroker::onMessage(const espMqttClientTypes::MessageProperties& properties, const char* topic, const uint8_t*  payload, size_t length, size_t index, size_t total_length)
#endif
{
	uint8_t mqttMessageBuffer[32];

    // Files are streamed straight to the file system, so they can be much bigger than mqttMessageBuffer
    size_t homeLength = strlen(home);
    size_t filesLength = strlen(filesTopic + 1);
    if (strncmp(topic, home, homeLength) == 0 && strncmp(topic + homeLength, filesTopic + 1, filesLength) == 0) {
        onFileMessage(topic + homeLength + filesLength, (const uint8_t*)payload, length, index, total_length);
        return;
    }

		// payload is bigger then max: return chunked
	if (total_length >= sizeof(mqttMessageBuffer)) {
		Serial.printf("MQTT message too large (%d): topic=%s\n", total_length, topic);	// payload isn't null terminated
		return;
	}

	// add data and dispatch when done
	memcpy(&mqttMessageBuffer[index], payload, length);
	if (index + length == total_length) {
		// message is complete here
		mqttMessageBuffer[total_length] = 0;

        /*
         e.g. home = "/fred"
         topic = "/fred/topic"
         topicIndex = 5
         */
        int topicIndex = strlen(home);
        if (strcmp(topic, "homeassistant/status") == 0) {
            if (strcmp("online", (const char*)mqttMessageBuffer) == 0) {
                Serial.println("HA online");
                requestMqttDiscovery();
            }
        } else if (strcmp(topic + topicIndex, powerTopic + 1) == 0) {
            if (strcmp((const char*)mqttMessageBuffer, "OFF") == 0) {
                ipsClock->setPower(false);
            } else {
                screenSaver->reset();
                // Home Assistant also sends ON after a new brightness or face, which shouldn't end Dim or Matrix
                if (!ipsClock->isLit()) {
                    ipsClock->setPower(true);
                }
            }
        } else if (strcmp(topic + topicIndex, ledsStateTopic + 1) == 0) {
            bool on = strcmp((const char*)mqttMessageBuffer, "OFF") != 0;
            if (on != (Backlights::getLEDPattern().value != Backlights::dark)) {
                setConfigItem(Backlights::getLEDPattern(), String(on ? Backlights::lastPattern : (byte)Backlights::dark).c_str());
            }
        } else if (strcmp(topic + topicIndex, ledsHSTopic + 1) == 0) {
            float hue, sat;

            if (readHueSaturation((const char*)mqttMessageBuffer, hue, sat)) {
                setConfigNumber(Backlights::getLEDHue(), String((int)lroundf(hue * 255 / 360)).c_str(), 0, 255);
                setConfigNumber(Backlights::getLEDSaturation(), String((int)lroundf(sat * 255 / 100)).c_str(), 0, 255);
                // Rainbow and Aurora go through every hue, so they wouldn't show it
                byte pattern = Backlights::getLEDPattern().value;
                if (pattern != Backlights::pulse && pattern != Backlights::breath && pattern != Backlights::constant) {
                    setConfigItem(Backlights::getLEDPattern(), String((int)Backlights::constant).c_str());
                }
            }
        } else if (strcmp(topic + topicIndex, faceHSTopic + 1) == 0) {
            float hue, sat;

            if (readHueSaturation((const char*)mqttMessageBuffer, hue, sat)) {
                // White is the face as it is. A light has no other way to say that.
                bool white = sat < 1;
                if (!white) {
                    setConfigNumber(IPSClock::getFaceHue(), String((int)lroundf(hue * 255 / 360)).c_str(), 0, 255);
                    setConfigNumber(IPSClock::getFaceSaturation(), String((int)lroundf(sat * 255 / 100)).c_str(), 0, 255);
                }
                setConfigItem(IPSClock::getFaceTint(), String((int)(white ? IPSClock::ORIGINAL : IPSClock::ONE_COLOR)).c_str());
            }
        } else if (strcmp(topic + topicIndex, matrixStateTopic + 1) == 0) {
            if (strcmp((const char*)mqttMessageBuffer, "OFF") == 0) {
                screenSaver->reset();
            } else if (!ipsClock->isPoweredOff() && ipsClock->clockOn()) {
                screenSaver->start(true);
            }
        } else if (strcmp(topic + topicIndex, matrixHSTopic + 1) == 0) {
            float hue, sat;

            if (readHueSaturation((const char*)mqttMessageBuffer, hue, sat)) {
                // Or it would go straight on to other colors
                setConfigItem(DigitalRainAnimation::getMatrixHueCycling(), "false");
                setConfigNumber(DigitalRainAnimation::getMatrixHue(), String((int)lroundf(hue * 255 / 360)).c_str(), 0, 255);
                setConfigNumber(DigitalRainAnimation::getMatrixSaturation(), String((int)lroundf(sat * 255 / 100)).c_str(), 0, 255);
            }
        } else if (strcmp(topic + topicIndex, screenSaverTopic + 1) == 0) {
            if (strcmp((const char*)mqttMessageBuffer, "OFF") == 0) { 
                screenSaver->reset();
            } else {
                screenSaver->start();
            }
        } else if (strcmp(topic + topicIndex, brightnessTopic + 1) == 0) {
            setConfigNumber(IPSClock::getBrightnessConfig(), (const char*)mqttMessageBuffer, 10, 255);
        } else if (strcmp(topic + topicIndex, displayTopic + 1) == 0) {
            setConfigNumber(IPSClock::getTimeOrDate(), (const char*)mqttMessageBuffer, IPSClock::TIME, IPSClock::SLIDE_SHOW);
        } else if (strcmp(topic + topicIndex, customDataTopic + 1) == 0) {
            IPSClock::setCustomData((const char*)mqttMessageBuffer);	// Ignored if it is too long
#if (NUM_LEDS > 6)
        } else if (strcmp(topic + topicIndex, backlightStateTopic + 1) == 0) {
            if (strcmp((const char*)mqttMessageBuffer, "OFF") == 0) {
                Backlights::backlightState = false;
            } else {
                Backlights::backlightState = true;
            }
        } else if (strcmp(topic + topicIndex, backlightHSTopic + 1) == 0) {
            float hue, sat;

            if (readHueSaturation((const char*)mqttMessageBuffer, hue, sat)) {
                Backlights::backlightHue = hue * 255 / 360;
                Backlights::backlightSaturation = sat * 255 / 100;
            }
        } else if (strcmp(topic + topicIndex, backlightBrightnessTopic + 1) == 0) {
            Backlights::backlightBrightness = atoi((const char*)mqttMessageBuffer);
        } else if (strcmp(topic + topicIndex, underlightStateTopic + 1) == 0) {
            if (strcmp((const char*)mqttMessageBuffer, "OFF") == 0) {
                Backlights::backlightState = false;
            } else {
                Backlights::backlightState = true;
            }
        } else if (strcmp(topic + topicIndex, underlightHSTopic + 1) == 0) {
            float hue, sat;

            if (readHueSaturation((const char*)mqttMessageBuffer, hue, sat)) {
                Backlights::underlightHue = hue * 255 / 360;
                Backlights::underlightSaturation = sat * 255 / 100;
            }
        } else if (strcmp(topic + topicIndex, underlightBrightnessTopic + 1) == 0) {
            Backlights::underlightBrightness = atoi((const char*)mqttMessageBuffer);
#endif
        } else if (strcmp(topic + topicIndex, restartTopic + 1) == 0
                || (strcmp(topic + topicIndex, faceTintTopic + 1) == 0 && strcmp((const char*)mqttMessageBuffer, restartEffect) == 0)) {
            // A retained restart message would be redelivered on every connect, causing a reboot loop
            if (!properties.retain) {
                config.commit();
                ESP.restart();
            }
        } else if (strcmp(topic + topicIndex, screenSaverModeTopic + 1) == 0) {
            setConfigItem(ScreenSaver::getScreenSaver(), (const char*)mqttMessageBuffer);
        } else {
            setSetting(topic + topicIndex, (const char*)mqttMessageBuffer);
        }
	}

    requestMqttPublish();
}

// Same as a change from the web UI
void MQTTBroker::setConfigItem(BaseConfigItem &item, const char *value) {
    item.fromString(value);
    item.put();
    broadcastUpdate(item);
    item.notify();
}

// Keeps the number in range like the web UI does, the rest of the clock assumes it is
void MQTTBroker::setConfigNumber(BaseConfigItem &item, const char *value, int min, int max) {
    setConfigItem(item, String(constrain(atoi(value), min, max)).c_str());
}

// Ignores anything that isn't one of the options in lower case
void MQTTBroker::setConfigOption(BaseConfigItem &item, const char *value, const char *const *options) {
    for (int i = 0; options[i] != 0; i++) {
        String option(options[i]);
        option.toLowerCase();
        if (option == value) {
            setConfigItem(item, value);
            return;
        }
    }
}

// Ignores anything that isn't a number in range. The weather service puts it straight into the request URL.
void MQTTBroker::setConfigCoordinate(BaseConfigItem &item, const char *value, int min, int max) {
    char *end;
    double degrees = strtod(value, &end);
    if (end == value || *end != 0 || !isfinite(degrees) || degrees < min || degrees > max) {
        return;
    }

    // The entity's step, about 100 m. The longest, -180.000, fits in the 10 characters the item holds.
    char coordinate[12];
    snprintf(coordinate, sizeof(coordinate), "%.3f", degrees);
    setConfigItem(item, coordinate);
}

// A whole number, without anything after it
static bool toWholeNumber(const String &value, long &number) {
    char *end;
    number = strtol(value.c_str(), &end, 10);
    return value.length() > 0 && *end == 0;
}

bool MQTTBroker::checkSetting(const char *item, const String &value, String &why) {
    for (const Setting &setting : settings) {
        if (strcmp(item, setting.item) != 0) {
            continue;
        }

        long number;
        if (setting.type == SWITCH) {
            why = "Must be true or false";
            return value == "true" || value == "false";
        } else if (setting.type == TEXT_SELECT || setting.type == SELECT) {
            why = "Must be one of ";
            const char *separator = "";
            for (int i = 0; setting.options[i] != 0; i++) {
                String option(setting.options[i]);
                if (option.length() == 0) {
                    continue;   // Can't be selected
                }
                if (setting.type == TEXT_SELECT) {
                    option.toLowerCase();
                    if (option == value) {
                        return true;
                    }
                    why += separator;
                    why += option;
                } else {
                    if (toWholeNumber(value, number) && number == i) {
                        return true;
                    }
                    why += separator;
                    why += String(i) + " (" + option + ")";
                }
                separator = ", ";
            }
            return false;
        } else if (setting.type == COORDINATE) {
            char *end;
            double degrees = strtod(value.c_str(), &end);
            why = String("Must be a number from ") + setting.min + " to " + setting.max;
            return end != value.c_str() && *end == 0 && isfinite(degrees) && degrees >= setting.min && degrees <= setting.max;
        } else {
            why = String("Must be a whole number from ") + setting.min + " to " + setting.max;
            return toWholeNumber(value, number) && number >= setting.min && number <= setting.max;
        }
    }

    return true;
}

// topic looks like /set/<item name>, where the item is one of the settings or selects a file
void MQTTBroker::setSetting(const char *topic, const char *value) {
    const char *setPrefix = "/set/";
    size_t prefixLength = strlen(setPrefix);

    if (strncmp(topic, setPrefix, prefixLength) != 0) {
        return;
    }

    const char *name = topic + prefixLength;
    BaseConfigItem *item = rootConfig.get(name);
    if (item == 0) {
        return;
    }

    for (const FileSet &fileSet : fileSets) {
        if (strcmp(name, fileSet.item) == 0) {
            setConfigItem(*item, value);
            return;
        }
    }

    for (const Setting &setting : settings) {
        if (strcmp(name, setting.item) == 0) {
            if (setting.type == SWITCH) {
                setConfigItem(*item, value);    // "true", anything else is false
            } else if (setting.type == TEXT_SELECT) {
                setConfigOption(*item, value, setting.options);
            } else if (setting.type == COORDINATE) {
                setConfigCoordinate(*item, value, setting.min, setting.max);
            } else {
                int max = setting.max;
                if (setting.type == SELECT) {
                    for (max = 0; setting.options[max + 1] != 0; max++);
                }
                setConfigNumber(*item, value, setting.min, max);
            }
            return;
        }
    }
}

/*
 * Uploads or deletes a .tar.gz file in one of the file sets. path is <action>/<set>/<name>,
 * e.g. "upload/slides/solar" or "delete/faces/neon". Uploads arrive in chunks which are written
 * to a temporary file that replaces the real one once the whole file has been received.
 */
void MQTTBroker::onFileMessage(const char *path, const uint8_t *payload, size_t length, size_t index, size_t total_length) {
    if (index == 0) {
        startFileMessage(path, payload, length, total_length);
    }

    if (uploadFile) {
        if (uploadFile.write(payload, length) != length) {
            fileError = "write failed";
            uploadFile.close();
            LittleFS.remove(uploadTempFile);
        }
        fsChanged();
    }

    if (index + length < total_length) {
        return;     // Wait for the rest of the file
    }

    if (fileError == 0) {
        String fullName = "/ips/" + fileDir + "/" + fileName + ".tar.gz";

        if (uploadFile) {
            uploadFile.close();
            LittleFS.remove(fullName);
            if (!LittleFS.rename(uploadTempFile, fullName)) {
                fileError = "rename failed";
            }
        } else if (!LittleFS.remove(fullName)) {
            fileError = "file not found";
        }
        fsChanged();
    }

    publishFileStatus();

    if (fileError == 0) {
        filesChanged(fileDir, fileName, fileAction == "upload");
    }
}

void MQTTBroker::startFileMessage(const char *path, const uint8_t *payload, size_t length, size_t total_length) {
    if (uploadFile) {
        // The previous upload never finished
        uploadFile.close();
    }

    // The subscription only matches topics with exactly three levels after ~/files/
    String pathStr(path);
    int dirStart = pathStr.indexOf('/') + 1;
    int nameStart = pathStr.indexOf('/', dirStart) + 1;

    fileAction = pathStr.substring(0, dirStart - 1);
    fileDir = pathStr.substring(dirStart, nameStart - 1);
    fileName = pathStr.substring(nameStart);
    if (fileName.endsWith(".tar.gz")) {
        fileName.remove(fileName.length() - 7);
    }
    fileError = 0;

    if (fileDir == "slides" && fileName == "blank") {
        fileError = "not a file";    // It's how to have no slide show
    } else if (findFileSet(fileDir) == 0) {
        fileError = "unknown set";
    } else if (!ImageUnpacker::isValidName(fileName)) {
        fileError = "invalid name";
    } else if (fileAction == "upload") {
        LittleFS.remove(uploadTempFile);    // In case an earlier upload was cut short by a reset
        fsChanged();    // Also means the space check below uses an up to date figure

        // Check for the gzip magic number
        if (total_length < 2 || payload[0] != 0x1f || (length > 1 && payload[1] != 0x8b)) {
            fileError = "not a .tar.gz file";
        } else if (total_length + 8192 > fsFreeBytes()) {
            fileError = "not enough space";
        } else {
            uploadFile = LittleFS.open(uploadTempFile, "w");
            if (!uploadFile) {
                fileError = "could not create file";
            }
        }
    } else if (fileAction != "delete") {
        fileError = "unknown action";
    }
}

void MQTTBroker::publishFileStatus() {
    JsonDocument doc;

    doc["action"] = fileAction;
    doc["set"] = fileDir;
    doc["name"] = fileName;
    doc["status"] = fileError == 0 ? "ok" : fileError;

    String payload;
    serializeJson(doc, payload);
    client.publish(fileStatusTopic, 1, false, payload.c_str());
}

// HTML, with a class for theme.css to color it by. No quotes, as the web UI puts it in a selector in some.
String MQTTBroker::statusJSON() {
    String status;
    if (!configured) {
        status = "<b>Off</b>, as there's no broker IP address";
    } else if (client.connected()) {
        status = "<b class=status-on>Connected</b>";
    } else if (problem != 0) {
        status = String("<b class=status-off>Not connected</b>, ") + problem;
    } else {
        status = "<b>Connecting</b>";
    }
    status.replace("'", "&#39;");
    return "\"mqtt_status\":\"" + status + "\"";
}

void MQTTBroker::broadcastStatus() {
    broadcastUpdate("{\"type\":\"sv.update\",\"value\":{" + statusJSON() + "}}");
}

bool MQTTBroker::init(const String& id) {
    this->id = id;

    ConnectionLog::mqttStopped();
    client.disconnect();
    configured = false;
    problem = 0;

    IPAddress ipAddress;
    if (ipAddress.fromString(getHost().value.c_str())) {
        sprintf(home, "clock/%s", id.c_str());
        sprintf(volatileStateTopic, "clock/%s/volatile/state", id.c_str());
        sprintf(persistentStateTopic, "clock/%s/persistent/state", id.c_str());
        sprintf(availabilityTopic, "clock/%s/availability", id.c_str());
        sprintf(connectedTopic, "clock/%s/connected", id.c_str());
        sprintf(fileStatusTopic, "clock/%s/files/status", id.c_str());

        client.setServer(getHost().value.c_str(), getPort());
        client.setCredentials(getUser().value.c_str(),getPassword().value.c_str());
        client.setWill(availabilityTopic, 2, true, "offline");
        screenSaver->setChangeCallback([this](bool isOff) { requestMqttPublish(); });
        
        reconnect = true;
        configured = true;
    }
    broadcastStatus();

    return configured;
}

void MQTTBroker::connect() {
    if (WiFi.isConnected() && !wifiManager->isAP()) {
//        Serial.println("Connecting to MQTT...");
        client.connect();
    }
}

void MQTTBroker::checkConnection() {
    if (configured && reconnect && (millis() - lastReconnect >= 2000)) {
        lastReconnect = millis();
        connect();
    }

    // AsyncMqttClient aborts if it can't allocate a packet
    if (millis() - lastHeartbeat >= 30000 && client.connected() && ESP.getMaxAllocHeap() >= 4096) {
        sendHeartbeat();
    }
}

// For the Connection entity, which is off once these have stopped for a while
void MQTTBroker::sendHeartbeat() {
    lastHeartbeat = millis();
    client.publish(connectedTopic, 0, false, "ON");
}

// Returns false if the state couldn't be published right now and should be tried again later
bool MQTTBroker::publishState() {
    if (client.connected()) {
        // Takes a lot of memory, so try again later if the weather is being fetched
        if (xSemaphoreTake(memMutex, 0) == pdTRUE)
        {
            // AsyncMqttClient aborts if it can't allocate a packet, so leave plenty of room
            if (ESP.getMaxAllocHeap() < 12 * 1024) {
                xSemaphoreGive(memMutex);
                return false;
            }

            JsonDocument volatileState;
            volatileState["screen_saver_on"] = screenSaver->isOn() ? "ON" : "OFF";
            volatileState["brightness"] = IPSClock::getBrightnessConfig().value;
            volatileState["custom"] = IPSClock::getCustomData().value;
            volatileState["display"] = IPSClock::getTimeOrDate().value;

            volatileState["power"] = ipsClock->isLit() ? "ON" : "OFF";
            volatileState["leds"] = ipsClock->ledsOn() && Backlights::getLEDPattern().value != Backlights::dark ? "ON" : "OFF";
            volatileState["matrix"] = matrixShowing() ? "ON" : "OFF";

#if (NUM_LEDS > 6)
            volatileState["backlight_state"] = Backlights::backlightState ? "ON" : "OFF";
            JsonArray blArray = volatileState["backlight_hs"].to<JsonArray>();
            blArray.add(360.0 * Backlights::backlightHue / 255.0);
            blArray.add(100.0 * Backlights::backlightSaturation / 255.0);
            volatileState["backlight_brightness"] = Backlights::backlightBrightness;
            volatileState["underlight_state"] = Backlights::backlightState ? "ON" : "OFF";  // backlight and underlight share the same state
            JsonArray ulArray = volatileState["underlight_hs"].to<JsonArray>();
            ulArray.add(360.0 * Backlights::underlightHue / 255.0);
            ulArray.add(100.0 * Backlights::underlightSaturation / 255.0);
            volatileState["underlight_brightness"] = Backlights::underlightBrightness;
#endif
            char buffer[448];
            serializeJson(volatileState, buffer);
            client.publish(volatileStateTopic, 1, false, buffer);

            // Leave out the MQTT credentials, the weather API key, the web UI login and the access point password, anyone subscribed to the broker can read this
            const char *excludes[] = { "mqtt", "weather", "web_login", "access_point", 0 };
            const char *weatherExcludes[] = { "weather_token", 0 };
            String persistentState;
            persistentState.reserve(1500);
            persistentState += "{";
            persistentState += rootConfig.toJSON(true, excludes);
            persistentState += ",\"weather\":";
            persistentState += rootConfig.get("weather")->toJSON(false, weatherExcludes);
            persistentState += "}";
            client.publish(persistentStateTopic, 1, false, persistentState.c_str());

            xSemaphoreGive(memMutex);
        } else {
            // Serial.println("Gave up waiting for memory semaphore");
            return false;
        }
    }

    return true;
}

/*
 * Called by the clock task. Building and queueing all the discovery messages takes a lot of
 * memory, so this returns false without doing anything if the weather is being fetched or
 * images are being unpacked, and should be tried again later.
 */
bool MQTTBroker::sendHADiscoveryMessage() {
    if (xSemaphoreTake(memMutex, 0) != pdTRUE) {
        return false;
    }

    if (!client.connected()) {
        xSemaphoreGive(memMutex);
        return true;    // It's asked for again once it connects
    }

    deviceDescribed = false;

    JsonDocument doc;

    if (isShown(DISPLAYS)) {
        doc["name"] = "Screen Saver Mode";
        doc["ent_cat"] = "config";
        doc["icon"] = "mdi:matrix";
        doc["stat_t"] = "~/persistent/state";
        doc["cmd_t"] = screenSaverModeTopic;
        // The clock task treats anything other than 0 (ScreenSaver::BLANK) as Matrix
        doc["val_tpl"] = "{{ 'Blank' if value_json.matrix.screen_saver == 0 else 'Matrix' }}";
        doc["command_template"] = "{{ 0 if value == 'Blank' else 1 }}";

        JsonArray modeArray = doc["options"].to<JsonArray>();
        modeArray.add("Blank");
        modeArray.add("Matrix");

        publishDiscovery("select", "screen_saver_mode", doc);
    } else {
        removeEntity("select", "screen_saver_mode");
    }

    doc["name"] = "LEDs";
    doc["icon"] = "mdi:television-ambient-light";
    doc["cmd_t"] = ledsStateTopic;
    doc["stat_t"] = volatileStateTopic;
    doc["stat_val_tpl"] = "{{value_json.leds}}";
    doc["bri_stat_t"] = persistentStateTopic;
    doc["bri_cmd_t"] = "~/set/led_value";
    doc["bri_val_tpl"] = "{{value_json.leds.led_value}}";
    doc["hs_stat_t"] = persistentStateTopic;
    doc["hs_cmd_t"] = ledsHSTopic;
    doc["hs_val_tpl"] = "{{value_json.leds.led_hue * 360 / 255}},{{value_json.leds.led_saturation * 100 / 255}}";
    doc["fx_stat_t"] = persistentStateTopic;
    doc["fx_cmd_t"] = "~/set/led_pattern";
    String names;
    String values;
    JsonArray fxArray = doc["fx_list"].to<JsonArray>();
    for (int i = 0; ledPatterns[i] != 0; i++) {
        // Dark is the light being off
        const char *pattern = i == Backlights::dark ? "" : ledPatterns[i];
        names += String(i > 0 ? "," : "") + "'" + pattern + "'";
        if (*pattern != 0) {
            fxArray.add(pattern);
            values += String(values.length() > 0 ? "," : "") + "'" + pattern + "':" + i;
        }
    }
    doc["fx_val_tpl"] = String("{{ [") + names + "][value_json.leds.led_pattern] }}";
    doc["fx_cmd_tpl"] = String("{{ {") + values + "}[value] }}";

    if (!isShown(LEDS)) {
        doc.clear();
    }
    publishDiscovery("light", "leds", doc);

    doc["name"] = "Matrix";
    doc["icon"] = "mdi:matrix";
    doc["cmd_t"] = matrixStateTopic;
    doc["stat_t"] = volatileStateTopic;
    doc["stat_val_tpl"] = "{{value_json.matrix}}";
    doc["bri_stat_t"] = persistentStateTopic;
    doc["bri_cmd_t"] = "~/set/matrix_value";
    doc["bri_val_tpl"] = "{{value_json.matrix.matrix_value}}";
    doc["hs_stat_t"] = persistentStateTopic;
    doc["hs_cmd_t"] = matrixHSTopic;
    doc["hs_val_tpl"] = "{{value_json.matrix.matrix_hue * 360 / 255}},{{value_json.matrix.matrix_saturation * 100 / 255}}";
    doc["fx_stat_t"] = persistentStateTopic;
    doc["fx_cmd_t"] = "~/set/matrix_hue_cycling";
    doc["fx_val_tpl"] = "{{ 'Color Cycle' if value_json.matrix.matrix_hue_cycling else 'One Color' }}";
    doc["fx_cmd_tpl"] = "{{ 'true' if value == 'Color Cycle' else 'false' }}";
    JsonArray matrixArray = doc["fx_list"].to<JsonArray>();
    matrixArray.add("One Color");
    matrixArray.add("Color Cycle");

    if (!isShown(MATRIX_LIGHT)) {
        doc.clear();
    }
    publishDiscovery("light", "matrix", doc);

    // Entities from older firmware, which Home Assistant keeps until they're removed. The text to show
    // and the screen saver still have their topics. The Clock and Matrix lights do what the others did.
    removeEntity("text", "custom");
    removeEntity("switch", "power");
    removeEntity("switch", "screen_saver");
    removeEntity("number", "brightness");
    removeEntity("button", "restart");
#if (NUM_LEDS <= 6)
    removeEntity("light", "backlight");
#else
    doc["name"] = "Backlight";
    doc["icon"] = "mdi:television-ambient-light";	// The LEDs behind the displays

    doc["cmd_t"] = backlightStateTopic;
    doc["stat_t"] = volatileStateTopic;
    doc["stat_val_tpl"] = "{{value_json.backlight_state}}";

    doc["bri_stat_t"] = volatileStateTopic;
    doc["bri_cmd_t"] = backlightBrightnessTopic;
    doc["bri_val_tpl"] = "{{value_json.backlight_brightness}}";
    doc["hs_stat_t"] = volatileStateTopic;
    doc["hs_cmd_t"] = backlightHSTopic;
    doc["hs_val_tpl"] = "{{value_json.backlight_hs | join(',')}}";
    doc["clrm"] = true;
    JsonArray blArray = doc["sup_clrm"].to<JsonArray>();
    blArray.add("hs");

    if (!isShown(LEDS)) {
        doc.clear();
    }
    publishDiscovery("light", "backlight", doc);

    doc["name"] = "Underlight";
    doc["icon"] = "mdi:led-strip-variant";

    doc["cmd_t"] = underlightStateTopic;
    doc["stat_t"] = volatileStateTopic;
    doc["stat_val_tpl"] = "{{value_json.underlight_state}}";

    doc["bri_stat_t"] = volatileStateTopic;
    doc["bri_cmd_t"] = underlightBrightnessTopic;
    doc["bri_val_tpl"] = "{{value_json.underlight_brightness}}";
    doc["hs_stat_t"] = volatileStateTopic;
    doc["hs_cmd_t"] = underlightHSTopic;
    doc["hs_val_tpl"] = "{{value_json.underlight_hs | join(',')}}";
    doc["clrm"] = true;
    JsonArray ulArray = doc["sup_clrm"].to<JsonArray>();
    ulArray.add("hs");

    if (!isShown(LEDS)) {
        doc.clear();
    }
    publishDiscovery("light", "underlight", doc);
#endif

    doc["name"] = "Display Content";
    doc["icon"] = "mdi:view-carousel-outline";

    doc["cmd_t"] = displayTopic;
    doc["stat_t"] = volatileStateTopic;
    doc["val_tpl"] = "{% if value_json.display == 0 %}Time{% elif value_json.display == 1 %}Date{% elif value_json.display == 2 %}Weather{% elif value_json.display == 3 %}Slideshow{% endif %}";
    doc["command_template"] = "{% if value == 'Time' %}0{% elif value == 'Date' %}1{% elif value == 'Weather' %}2{% elif value == 'Slideshow' %}3{% endif %}";

    JsonArray optArray = doc["options"].to<JsonArray>();
    for (int i = 0; displayStates[i] != 0; i++) {
        optArray.add(displayStates[i]);
    }

    if (!isShown(CONTENT)) {
        doc.clear();
    }
    publishDiscovery("select", "display", doc);

    sendClockDiscovery(doc);

    for (const Setting &setting : settings) {
        sendSettingDiscovery(setting, doc);
    }

    for (const FileSet &fileSet : fileSets) {
        sendFileDiscovery(fileSet.dir);
    }

    // The entities don't use the availability topic. The broker says the clock is offline as soon as it loses
    // the connection, often just for a few seconds, and everything would be unavailable, setting off
    // automations. Instead they keep their last state, and this one says whether the clock is connected.
    doc["name"] = "Connection";
    doc["ent_cat"] = "diagnostic";
    doc["dev_cla"] = "connectivity";
    doc["stat_t"] = connectedTopic;
    doc["off_dly"] = 120;   // Seconds, several heartbeats
    publishDiscovery("binary_sensor", "connected", doc);

    client.publish(availabilityTopic, 2, true, "online");
    sendHeartbeat();

    xSemaphoreGive(memMutex);

    requestMqttPublish();

    return true;
}

void MQTTBroker::removeEntity(const char *component, const char *objectId) {
    JsonDocument empty;
    publishDiscovery(component, objectId, empty);
}

void MQTTBroker::sendSettingDiscovery(const Setting &setting, JsonDocument &doc) {
    String value = String("value_json.") + setting.group + "." + setting.item;
    const char *component = "number";

    doc["name"] = setting.name;
    doc["icon"] = setting.icon;
    doc["stat_t"] = "~/persistent/state";
    doc["cmd_t"] = String("~/set/") + setting.item;
    if (setting.entity >= CLOCK_FORMAT) {
        doc["ent_cat"] = "config";
    }

    if (setting.type == NUMBER || setting.type == COORDINATE) {
        doc["min"] = setting.min;
        doc["max"] = setting.max;
        if (setting.unit != 0) {
            doc["unit_of_meas"] = setting.unit;
        }
        if (setting.type == COORDINATE) {
            // Home Assistant ignores the whole entity if the step is smaller than 0.001
            doc["step"] = 0.001;
            doc["mode"] = "box";
        }
        doc["val_tpl"] = String("{{") + value + "}}";
    } else if (setting.type == SWITCH) {
        component = "switch";
        doc["pl_on"] = "true";
        doc["pl_off"] = "false";
        doc["val_tpl"] = String("{{ 'true' if ") + value + " else 'false' }}";
    } else if (setting.type == TEXT_SELECT) {
        // The options are single capitalized words, so capitalize turns "metric" back into "Metric"
        component = "select";
        JsonArray optArray = doc["options"].to<JsonArray>();
        for (int i = 0; setting.options[i] != 0; i++) {
            optArray.add(setting.options[i]);
        }
        doc["val_tpl"] = String("{{ ") + value + " | capitalize }}";
        doc["command_template"] = "{{ value | lower }}";
    } else {
        // e.g. {{ ['Blank','Dim','Matrix'][value_json.clock.dimming] }} and {{ {'Blank':0,'Dim':1,'Matrix':2}[value] }}
        component = "select";
        String names;
        String values;
        JsonArray optArray = doc["options"].to<JsonArray>();
        for (int i = 0; setting.options[i] != 0; i++) {
            const char *option = setting.options[i];
            names += String(i > 0 ? "," : "") + "'" + option + "'";
            if (*option != 0) {
                optArray.add(option);
                values += String(values.length() > 0 ? "," : "") + "'" + option + "':" + i;
            }
        }
        doc["val_tpl"] = String("{{ [") + names + "][" + value + "] }}";
        doc["command_template"] = String("{{ {") + values + "}[value] }}";
    }

    if (!isShown(setting.entity)) {
        doc.clear();    // Removes it
    }

    publishDiscovery(component, setting.item, doc);
}

void MQTTBroker::sendClockDiscovery(JsonDocument &doc) {
    // The clock as one light: the displays' power and brightness, and the face's color, whose choices are its effects
    String names;
    String values;
    JsonArray fxArray = doc["fx_list"].to<JsonArray>();
    for (int i = 0; faceTints[i] != 0; i++) {
        names += String(i > 0 ? "," : "") + "'" + faceTints[i] + "'";
        values += String("'") + faceTints[i] + "':" + i + ",";
        fxArray.add(faceTints[i]);
    }
    fxArray.add(restartEffect);
    doc["fx_cmd_t"] = faceTintTopic;
    doc["fx_cmd_tpl"] = String("{{ {") + values + "'" + restartEffect + "':'" + restartEffect + "'}[value] }}";
    doc["fx_stat_t"] = persistentStateTopic;
    doc["fx_val_tpl"] = String("{{ [") + names + "][value_json.face_color.face_tint] }}";
    doc["name"] = "Clock";
    doc["icon"] = "mdi:clock-digital";
    doc["cmd_t"] = powerTopic;
    doc["stat_t"] = volatileStateTopic;
    doc["stat_val_tpl"] = "{{value_json.power}}";
    doc["bri_cmd_t"] = brightnessTopic;
    doc["bri_cmd_tpl"] = "{{ [value, 10] | max }}";    // The clock refuses anything darker
    doc["bri_stat_t"] = volatileStateTopic;
    doc["bri_val_tpl"] = "{{value_json.brightness}}";
    doc["hs_cmd_t"] = faceHSTopic;
    doc["hs_stat_t"] = persistentStateTopic;
    // White unless it's in one color, see onMessage()
    doc["hs_val_tpl"] = "{% set c = value_json.face_color %}{% if c.face_tint == 1 %}{{c.face_hue * 360 / 255}},{{c.face_saturation * 100 / 255}}{% else %}0,0{% endif %}";

    if (!isShown(CLOCK_LIGHT)) {
        doc.clear();
    }
    publishDiscovery("light", "clock", doc);
}

/*
 * Sends the discovery message for the select that picks a file from /ips/<dir>. The options are
 * the files in that directory, so it is sent again whenever they change.
 */
void MQTTBroker::sendFileDiscovery(const String& dir) {
    const FileSet *fileSet = findFileSet(dir);

    if (fileSet == 0 || !client.connected()) {
        return;
    }

    JsonDocument doc;

    if (!isShown(fileSet->entity)) {
        removeEntity("select", fileSet->item);
        return;
    }

    JsonArray optArray = doc["options"].to<JsonArray>();

    String dirName = "/ips/" + dir;
    fs::File dirFile = LittleFS.open(dirName);
    String name = dirFile.getNextFileName();
    while (name.length() > 0) {
        if (name.endsWith(".tar.gz")) {
            String option = name.substring(dirName.length() + 1, name.length() - 7);
            if (dir != "slides" || option != "blank") {     // Added below, as it isn't really a file
                optArray.add(option);
            }
        }
        name = dirFile.getNextFileName();
    }
    dirFile.close();
    if (dir == "slides") {
        optArray.add("blank");
    }

    if (optArray.size() > 0) {
        doc["name"] = fileSet->name;
        doc["icon"] = fileSet->icon;
        doc["cmd_t"] = String("~/set/") + fileSet->item;
        doc["stat_t"] = "~/persistent/state";
        doc["val_tpl"] = String("{{value_json.faces.") + fileSet->item + "}}";
    } else {
        // A select has to have options, so remove it until there is something to select
        doc.clear();
    }

    publishDiscovery("select", fileSet->item, doc);
}

/*
 * Adds the fields every entity shares to doc, publishes it as the entity's discovery message
 * and clears doc ready for the next entity. An empty doc removes the entity.
 */
void MQTTBroker::publishDiscovery(const char *component, const char *objectId, JsonDocument &doc, const char *uniqueId) {
    char discoveryTopic[128];
    sprintf(discoveryTopic, "homeassistant/%s/%s/%s/config", component, id.c_str(), objectId);

    String payload;
    if (doc.size() > 0) {
        doc["~"] = home;
        doc["unique_id"] = String(uniqueId != 0 ? uniqueId : objectId) + id;
        doc["dev"]["identifiers"][0] = WiFi.macAddress();
        // Home Assistant only needs the device details once, the rest just say which device they belong to
        if (!deviceDescribed) {
            deviceDescribed = true;
            doc["dev"]["configuration_url"] = "http://" + WiFi.localIP().toString() + "/";
            doc["dev"]["name"] = manifest[3];
            doc["dev"]["model"] = manifest[0];
            doc["dev"]["sw_version"] = manifest[1];
        }

        serializeJson(doc, payload);
        doc.clear();
    }

    // QoS 0 because AsyncMqttClient only sends one QoS 1 message at a time, often waiting for its
    // next poll half a second later. All of the discovery messages would take many seconds to go,
    // holding their memory while the weather is fetched, and if the client runs out of memory part
    // way through a QoS 1 message it stops sending altogether. Discovery is sent again on every
    // connect and whenever Home Assistant comes online, so nothing is lost if one goes missing.
    //
    // Retained so Home Assistant has the entities as soon as it connects to the broker. It only says
    // it is online once it has started, too late for automations that run at startup. An empty
    // retained message removes the entity from the broker as well.
    client.publish(discoveryTopic, 0, true, payload.c_str());
}