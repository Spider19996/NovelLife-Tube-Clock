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
#include "weather.h"
#include "ImageUnpacker.h"
#include "GLOBAL_DEFINES.h"

extern AsyncWiFiManager *wifiManager;
extern CompositeConfigItem rootConfig;
extern EEPROMConfig config;
extern ScreenSaver *screenSaver;
extern IPSClock *ipsClock;
extern bool matrixShowing();
extern void broadcastUpdate(const BaseConfigItem&);
extern void broadcastValues(const String &values);
extern void requestMqttPublish();
extern void onWeatherMessage(const char *message);
extern void requestMqttDiscovery();
extern SemaphoreHandle_t memMutex;

IRAMPtrArray<const char*> MQTTBroker::displayStates {
    "Time",
    "Date",
    "Weather",
    0
};

// Select options, indexed by the config item's value. "" is a value that can't be selected.
// Values match Backlights::patterns. 'Test' isn't offered by the web UI either.
static const char *const ledPatterns[] = { "Dark", "", "Constant", "Rainbow", "Pulse", "Breath", "Aurora", 0 };
// Values match IPSClock::FaceTint
static const char *const faceTints[] = { "Original", "One Color", "Rainbow", "Random", 0 };
enum SettingType { NUMBER, SELECT, SWITCH };

// A config item that can be set with ~/set/<item name>
struct Setting {
    SettingType type;
    const char *item;       // Also the entity's object id
    // These three are for its entity, if it has one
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
    { SELECT, "led_pattern", 0, 0, 0, MQTTBroker::NO_ENTITY, 0, 0, 0, ledPatterns },
    // Used by the Constant, Pulse and Breath patterns. Rainbow and Aurora cycle through the hues.
    { NUMBER, "led_hue", 0, 0, 0, MQTTBroker::NO_ENTITY, 0, 255 },
    { NUMBER, "led_saturation", 0, 0, 0, MQTTBroker::NO_ENTITY, 0, 255 },
    { NUMBER, "led_value", 0, 0, 0, MQTTBroker::NO_ENTITY, 0, 255 },
    // Used by the Rainbow, Pulse, Breath and Aurora patterns
    { NUMBER, "breath_per_min", "leds", "LEDs Speed", "mdi:speedometer", MQTTBroker::CONFIGURATION, 1, 20 },
    // Used by the Aurora pattern
    { NUMBER, "hue_per_led", "leds", "LEDs Colors Per LED", "mdi:gradient-horizontal", MQTTBroker::CONFIGURATION, 1, 10 },

    // Minutes, 0 is never
    { NUMBER, "screen_saver_delay", "matrix", "Screen Saver Delay", "mdi:timer-sand", MQTTBroker::CONFIGURATION, 0, 120 },

    // The matrix animation, shown by the screen saver
    { NUMBER, "matrix_hue", 0, 0, 0, MQTTBroker::NO_ENTITY, 0, 255 },
    { NUMBER, "matrix_saturation", 0, 0, 0, MQTTBroker::NO_ENTITY, 0, 255 },
    { NUMBER, "matrix_value", 0, 0, 0, MQTTBroker::NO_ENTITY, 0, 255 },
    { SWITCH, "matrix_hue_cycling", 0, 0, 0, MQTTBroker::NO_ENTITY },
    { NUMBER, "matrix_hue_cycle_time", "matrix", "Matrix Color Cycle Time", "mdi:timer-outline", MQTTBroker::CONFIGURATION, 1, 1200, "s" },
    { NUMBER, "matrix_speed", "matrix", "Matrix Speed", "mdi:speedometer", MQTTBroker::CONFIGURATION, 1, 50, "fps" },

    { SELECT, "face_tint", 0, 0, 0, MQTTBroker::NO_ENTITY, 0, 0, 0, faceTints },
    { NUMBER, "face_hue", 0, 0, 0, MQTTBroker::NO_ENTITY, 0, 255 },
    { NUMBER, "face_saturation", 0, 0, 0, MQTTBroker::NO_ENTITY, 0, 255 },
    { NUMBER, "face_value", 0, 0, 0, MQTTBroker::NO_ENTITY, 0, 255 },
    // Seconds on each of time, date and weather, 0 stays on one
    { NUMBER, "display_cycle", "cycle", "Display Cycle Time", "mdi:autorenew", MQTTBroker::CONFIGURATION, 0, 240, "s" },

    // The color of the weather's text and monochrome icons
    { NUMBER, "weather_hue", 0, 0, 0, MQTTBroker::NO_ENTITY, 0, 255 },
    { NUMBER, "weather_saturation", 0, 0, 0, MQTTBroker::NO_ENTITY, 0, 255 },
    { NUMBER, "weather_value", 0, 0, 0, MQTTBroker::NO_ENTITY, 0, 255 }
};

// The directories under /ips whose files can be chosen over MQTT, and the config item that selects one of them
struct FileSet {
    const char *dir;
    const char *item;
    const char *name;
    const char *icon;
};

static const FileSet fileSets[] = {
    { "faces", "clock_face", "Clock Face", "mdi:clock-digital" },
    { "weather", "weather_icons", "Weather Icons", "mdi:weather-partly-cloudy" }
};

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

// Reads a light's "hue,saturation" from Home Assistant, such as "120.5,80", which are up to 360 and 100, as
// the clock's 0 to 255. Not with sscanf, which would bring in 10 KB of the C library that only it uses, to
// read floats. strtod is in the firmware anyway.
static bool readHueSaturation(const char *message, int &hue, int &saturation) {
    char *end;
    hue = lround(strtod(message, &end) * 255 / 360);
    if (end == message || *end != ',') {
        return false;
    }

    const char *rest = end + 1;
    saturation = lround(strtod(rest, &end) * 255 / 100);
    return end != rest;
}

const char *MQTTBroker::getShortProblem() {
    switch (problemCode) {
        case 1: case 2: return "Abgelehnt!";
        case 3: return "Broker gestoert!";
        case 4: case 5: return "Login falsch!";
        default: return "Kein Kontakt!";
    }
}

BooleanConfigItem *MQTTBroker::getEntityGroups() {
    // In the order of EntityGroup. The configuration is off by default, to keep Home Assistant's list short.
    static BooleanConfigItem *const groups = new BooleanConfigItem[NUM_ENTITY_GROUPS] {
        { "ha_controls", true }, { "ha_configuration", false }
    };

    return groups;
}

static bool isShown(MQTTBroker::EntityGroup group) {
    return group < MQTTBroker::NUM_ENTITY_GROUPS && MQTTBroker::getEntityGroups()[group].value;
}

MQTTBroker::MQTTBroker() {
    // AsyncMqttClient adds callbacks to a list rather than replacing them, so only do this once
    client.onConnect([this](bool sessionPresent) { this->onConnect(sessionPresent); });
    client.onDisconnect([this](AsyncMqttClientDisconnectReason reason) { this->onDisconnect(reason); });
    client.onMessage([this](char* topic, char* payload, AsyncMqttClientMessageProperties properties, size_t length, size_t index, size_t total_length) {
        this->onMessage(topic, payload, properties, length, index, total_length); });
}

void MQTTBroker::onConnect(bool sessionPresent)
{
	reconnect = false;
	problem = 0;
	problemCode = 0;
	ConnectionLog::mqttConnected();
	broadcastStatus();
//	Serial.println("Connected to MQTT");
    char topic[64];

    client.subscribe("homeassistant/status", 2);

    strcpy(topic, home);
    strcat(topic, "/set/#");
    client.subscribe(topic, 0);

    // Discovery needs a lot of memory so let the clock task do it, see sendHADiscoveryMessage()
    requestMqttDiscovery();
}

void MQTTBroker::onDisconnect(AsyncMqttClientDisconnectReason reason)
{
//	Serial.printf("Disconnected from MQTT: %u\n", static_cast<uint8_t>(reason));

    reconnect = true;
    lastReconnect = millis();
    ConnectionLog::mqttLost(static_cast<uint8_t>(reason));

    // The numbers are the MQTT standard's, whichever client it is
    const char *why = "der Broker antwortet nicht";
    switch (static_cast<uint8_t>(reason)) {
        case 1: case 2: why = "vom Broker abgelehnt"; break;
        case 3: why = "der Broker ist nicht verfügbar"; break;
        case 4: case 5: why = "falscher Benutzer oder falsches Passwort"; break;
    }
    problemCode = static_cast<uint8_t>(reason);
    if (problem != why) {   // It tries again every 2 seconds, so only say so once
        problem = why;
        broadcastStatus();
    }
}

void MQTTBroker::onMessage(char* topic, char* payload, AsyncMqttClientMessageProperties properties, size_t length, size_t index, size_t total_length)
{
	// Bigger than the others
	if (strncmp(topic, home, strlen(home)) == 0 && strcmp(topic + strlen(home), weatherTopic + 1) == 0) {
		if (index == 0) {
			weatherMessage = "";
			weatherMessage.reserve(min(total_length, MAX_WEATHER_MESSAGE));
		}
		if (total_length <= MAX_WEATHER_MESSAGE) {
			weatherMessage.concat(payload, length);
		}
		if (index + length == total_length) {
			onWeatherMessage(weatherMessage.c_str());
			weatherMessage = String();
		}
		return;
	}

	char message[32];

	if (total_length >= sizeof(message)) {
		Serial.printf("MQTT message too large (%d): topic=%s\n", total_length, topic);	// payload isn't null terminated
		return;
	}

	// It can come in pieces
	memcpy(&message[index], payload, length);
	if (index + length == total_length) {
		message[total_length] = 0;
		handleMessage(topic, message, properties.retain);
	}

	requestMqttPublish();
}

void MQTTBroker::handleMessage(const char *topic, const char *message, bool retained) {
    if (strcmp(topic, "homeassistant/status") == 0) {
        if (strcmp(message, "online") == 0) {
            Serial.println("HA online");
            requestMqttDiscovery();
        }
        return;
    }

    // The topics here start with ~, which stands for home
    const char *subtopic = topic + strlen(home);
    auto isFor = [subtopic](const char *name) { return strcmp(subtopic, name + 1) == 0; };
    bool on = strcmp(message, "OFF") != 0;
    int hue, sat;

    if (isFor(powerTopic)) {
        if (on) {
            screenSaver->reset();
        }
        ipsClock->setPower(on);
    } else if (isFor(ledsStateTopic)) {
        if (on) {
            ipsClock->switchLEDsOn();   // In case a button switched them off
        }
        if (on != (Backlights::getLEDPattern().value != Backlights::dark)) {
            setConfigItem(Backlights::getLEDPattern(), String(on ? Backlights::lastPattern : (byte)Backlights::dark).c_str());
        }
    } else if (isFor(ledsHSTopic)) {
        if (readHueSaturation(message, hue, sat)) {
            setConfigNumber(Backlights::getLEDHue(), hue, 0, 255);
            setConfigNumber(Backlights::getLEDSaturation(), sat, 0, 255);
            // Rainbow and Aurora go through every hue, so they wouldn't show it
            byte pattern = Backlights::getLEDPattern().value;
            if (pattern != Backlights::pulse && pattern != Backlights::breath && pattern != Backlights::constant) {
                setConfigItem(Backlights::getLEDPattern(), String((int)Backlights::constant).c_str());
            }
        }
    } else if (isFor(faceHSTopic)) {
        if (readHueSaturation(message, hue, sat)) {
            // White is the face as it is. A light has no other way to say that.
            bool white = sat < 3;
            if (!white) {
                setConfigNumber(IPSClock::getFaceHue(), hue, 0, 255);
                setConfigNumber(IPSClock::getFaceSaturation(), sat, 0, 255);
            }
            setConfigItem(IPSClock::getFaceTint(), String((int)(white ? IPSClock::ORIGINAL : IPSClock::ONE_COLOR)).c_str());
        }
    } else if (isFor(matrixHSTopic)) {
        if (readHueSaturation(message, hue, sat)) {
            // Or it would go straight on to other colors
            setConfigItem(DigitalRainAnimation::getMatrixHueCycling(), "false");
            setConfigNumber(DigitalRainAnimation::getMatrixHue(), hue, 0, 255);
            setConfigNumber(DigitalRainAnimation::getMatrixSaturation(), sat, 0, 255);
        }
    } else if (isFor(weatherHSTopic)) {
        if (readHueSaturation(message, hue, sat)) {
            setConfigNumber(Weather::getWeatherHue(), hue, 0, 255);
            setConfigNumber(Weather::getWeatherSaturation(), sat, 0, 255);
        }
    } else if (isFor(matrixStateTopic) || isFor(screenSaverTopic)) {
        if (!on) {
            screenSaver->reset();
        } else if (isFor(screenSaverTopic) || !ipsClock->isPoweredOff()) {
            screenSaver->start();
        }
    } else if (isFor(brightnessTopic)) {
        setConfigNumber(IPSClock::getBrightnessConfig(), atoi(message), 10, 255);
    } else if (isFor(displayTopic)) {
        setConfigNumber(IPSClock::getTimeOrDate(), atoi(message), IPSClock::TIME, IPSClock::WEATHER);
    } else if (isFor(restartTopic) || (isFor(faceTintTopic) && strcmp(message, restartEffect) == 0)) {
        // A retained restart message would be redelivered on every connect, causing a reboot loop
        if (!retained) {
            config.commit();
            ESP.restart();
        }
    } else {
        setSetting(subtopic, message);
    }
}

// Same as a change from the web UI
void MQTTBroker::setConfigItem(BaseConfigItem &item, const char *value) {
    item.fromString(value);
    item.put();
    broadcastUpdate(item);
    item.notify();
}

// Keeps the number in range like the web UI does, the rest of the clock assumes it is
void MQTTBroker::setConfigNumber(BaseConfigItem &item, int value, int min, int max) {
    setConfigItem(item, String(constrain(value, min, max)).c_str());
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
            why = "Muss true oder false sein";
            return value == "true" || value == "false";
        } else if (setting.type == SELECT) {
            why = "Muss eins davon sein: ";
            const char *separator = "";
            for (int i = 0; setting.options[i] != 0; i++) {
                String option(setting.options[i]);
                if (option.length() == 0) {
                    continue;   // Can't be selected
                }
                if (toWholeNumber(value, number) && number == i) {
                    return true;
                }
                why += separator;
                why += String(i) + " (" + option + ")";
                separator = ", ";
            }
            return false;
        } else {
            why = String("Muss eine ganze Zahl sein von ") + setting.min + " bis " + setting.max;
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
            } else {
                int max = setting.max;
                if (setting.type == SELECT) {
                    for (max = 0; setting.options[max + 1] != 0; max++);
                }
                setConfigNumber(*item, atoi(value), setting.min, max);
            }
            return;
        }
    }
}

// HTML, with a class for app.css to color it by
String MQTTBroker::statusJSON() {
    String status;
    if (!configured) {
        status = "<b>Aus</b>, es ist keine Broker-IP-Adresse eingetragen";
    } else if (client.connected()) {
        status = "<b class=status-on>Verbunden</b>";
    } else if (problem != 0) {
        status = String("<b class=status-off>Nicht verbunden</b>, ") + problem;
    } else {
        status = "<b>Verbindet sich</b>";
    }
    status.replace("'", "&#39;");
    return "\"mqtt_status\":\"" + status + "\"";
}

void MQTTBroker::broadcastStatus() {
    broadcastValues(statusJSON());
}

bool MQTTBroker::init(const String& id) {
    this->id = id;

    ConnectionLog::mqttStopped();
    client.disconnect();
    configured = false;
    problem = 0;
    problemCode = 0;

    IPAddress ipAddress;
    if (ipAddress.fromString(getHost().value.c_str())) {
        sprintf(home, "clock/%s", id.c_str());
        sprintf(volatileStateTopic, "clock/%s/volatile/state", id.c_str());
        sprintf(persistentStateTopic, "clock/%s/persistent/state", id.c_str());
        sprintf(availabilityTopic, "clock/%s/availability", id.c_str());
        sprintf(connectedTopic, "clock/%s/connected", id.c_str());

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
        // Takes a lot of memory, so try again later if images are being unpacked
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
            volatileState["display"] = IPSClock::getTimeOrDate().value;

            volatileState["power"] = ipsClock->isPoweredOff() ? "OFF" : "ON";
            volatileState["leds"] = ipsClock->ledsOn() && Backlights::getLEDPattern().value != Backlights::dark ? "ON" : "OFF";
            volatileState["matrix"] = matrixShowing() ? "ON" : "OFF";

            char buffer[448];
            serializeJson(volatileState, buffer);
            client.publish(volatileStateTopic, 1, false, buffer);

            // Leave out the MQTT credentials, the web UI login and the access point password, anyone subscribed to the broker can read this
            const char *excludes[] = { "mqtt", "web_login", "access_point", 0 };
            String persistentState;
            persistentState.reserve(1500);
            persistentState += "{";
            persistentState += rootConfig.toJSON(true, excludes);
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
 * memory, so this returns false without doing anything if images are being unpacked, and should be tried again later.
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

    describeLight(doc, "LEDs", "mdi:television-ambient-light", "leds", "led");
    doc["cmd_t"] = ledsStateTopic;
    doc["stat_t"] = volatileStateTopic;
    doc["stat_val_tpl"] = "{{value_json.leds}}";
    doc["hs_cmd_t"] = ledsHSTopic;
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

    publishControl("light", "leds", doc);

    describeLight(doc, "Matrix", "mdi:matrix", "matrix", "matrix");
    doc["cmd_t"] = matrixStateTopic;
    doc["stat_t"] = volatileStateTopic;
    doc["stat_val_tpl"] = "{{value_json.matrix}}";
    doc["hs_cmd_t"] = matrixHSTopic;
    doc["fx_stat_t"] = persistentStateTopic;
    doc["fx_cmd_t"] = "~/set/matrix_hue_cycling";
    doc["fx_val_tpl"] = "{{ 'Color Cycle' if value_json.matrix.matrix_hue_cycling else 'One Color' }}";
    doc["fx_cmd_tpl"] = "{{ 'true' if value == 'Color Cycle' else 'false' }}";
    JsonArray matrixArray = doc["fx_list"].to<JsonArray>();
    matrixArray.add("One Color");
    matrixArray.add("Color Cycle");

    publishControl("light", "matrix", doc);

    // Always on, as it only has a color. Switching it off does nothing but send this state again.
    describeLight(doc, "Weather Color", "mdi:palette", "weather", "weather");
    doc["cmd_t"] = "~/set/weather_state";
    doc["stat_t"] = persistentStateTopic;
    doc["stat_val_tpl"] = "ON";
    doc["hs_cmd_t"] = weatherHSTopic;

    publishControl("light", "weather", doc);

    doc["name"] = "Display Content";
    doc["icon"] = "mdi:view-carousel-outline";

    doc["cmd_t"] = displayTopic;
    doc["stat_t"] = volatileStateTopic;
    doc["val_tpl"] = "{% if value_json.display == 0 %}Time{% elif value_json.display == 1 %}Date{% elif value_json.display == 2 %}Weather{% endif %}";
    doc["command_template"] = "{% if value == 'Time' %}0{% elif value == 'Date' %}1{% elif value == 'Weather' %}2{% endif %}";

    JsonArray optArray = doc["options"].to<JsonArray>();
    for (int i = 0; displayStates[i] != 0; i++) {
        optArray.add(displayStates[i]);
    }

    publishControl("select", "display", doc);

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
    // Counts from the last heartbeat, which can be 30 s before the connection was lost
    doc["off_dly"] = constrain(getConnectionTimeout().value, 30, 3600) + 30;
    publishDiscovery("binary_sensor", "connected", doc);

    client.publish(availabilityTopic, 2, true, "online");
    sendHeartbeat();

    xSemaphoreGive(memMutex);

    requestMqttPublish();

    return true;
}

// For an entity that's one of the CONTROLS, which is removed if they aren't shown
void MQTTBroker::publishControl(const char *component, const char *objectId, JsonDocument &doc) {
    if (!isShown(CONTROLS)) {
        doc.clear();
    }
    publishDiscovery(component, objectId, doc);
}

// The parts that the lights for a color have in common. Its settings are <prefix>_hue, <prefix>_saturation and
// <prefix>_value, in the config group.
void MQTTBroker::describeLight(JsonDocument &doc, const char *name, const char *icon, const String &group, const String &prefix) {
    String value = "{{value_json." + group + "." + prefix;

    doc["name"] = name;
    doc["icon"] = icon;
    doc["bri_stat_t"] = persistentStateTopic;
    doc["bri_cmd_t"] = "~/set/" + prefix + "_value";
    doc["bri_val_tpl"] = value + "_value}}";
    doc["hs_stat_t"] = persistentStateTopic;
    doc["hs_val_tpl"] = value + "_hue * 360 / 255}}," + value + "_saturation * 100 / 255}}";
}

// The settings with an entity are all numbers, the others are part of a light
void MQTTBroker::sendSettingDiscovery(const Setting &setting, JsonDocument &doc) {
    if (setting.entity == NO_ENTITY) {
        return;
    }

    if (isShown(setting.entity)) {
        doc["name"] = setting.name;
        doc["icon"] = setting.icon;
        doc["stat_t"] = "~/persistent/state";
        doc["cmd_t"] = String("~/set/") + setting.item;
        if (setting.entity == CONFIGURATION) {
            doc["ent_cat"] = "config";
        }
        doc["min"] = setting.min;
        doc["max"] = setting.max;
        if (setting.unit != 0) {
            doc["unit_of_meas"] = setting.unit;
        }
        doc["val_tpl"] = String("{{value_json.") + setting.group + "." + setting.item + "}}";
    }

    publishDiscovery("number", setting.item, doc);  // An empty one removes it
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

    publishControl("light", "clock", doc);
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

    JsonArray optArray = doc["options"].to<JsonArray>();
    ImageUnpacker::forEachSet("/ips/" + dir, [&optArray](const String &name, const String &path) { optArray.add(name); });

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

    publishControl("select", fileSet->item, doc);
}

/*
 * Adds the fields every entity shares to doc, publishes it as the entity's discovery message
 * and clears doc ready for the next entity. An empty doc removes the entity.
 */
void MQTTBroker::publishDiscovery(const char *component, const char *objectId, JsonDocument &doc) {
    char discoveryTopic[128];
    sprintf(discoveryTopic, "homeassistant/%s/%s/%s/config", component, id.c_str(), objectId);

    String payload;
    if (doc.size() > 0) {
        doc["~"] = home;
        doc["unique_id"] = String(objectId) + id;
        doc["dev"]["identifiers"][0] = WiFi.macAddress();
        // Home Assistant only needs the device details once, the rest just say which device they belong to
        if (!deviceDescribed) {
            deviceDescribed = true;
            doc["dev"]["configuration_url"] = "http://" + WiFi.localIP().toString() + "/";
            doc["dev"]["name"] = DEVICE_NAME;
            doc["dev"]["model"] = FIRMWARE_NAME;
            doc["dev"]["sw_version"] = FIRMWARE_VERSION;
        }

        serializeJson(doc, payload);
        doc.clear();
    }

    // QoS 0 because AsyncMqttClient only sends one QoS 1 message at a time, often waiting for its
    // next poll half a second later. All of the discovery messages would take many seconds to go,
    // holding their memory meanwhile, and if the client runs out of memory part
    // way through a QoS 1 message it stops sending altogether. Discovery is sent again on every
    // connect and whenever Home Assistant comes online, so nothing is lost if one goes missing.
    //
    // Retained so Home Assistant has the entities as soon as it connects to the broker. It only says
    // it is online once it has started, too late for automations that run at startup. An empty
    // retained message removes the entity from the broker as well.
    client.publish(discoveryTopic, 0, true, payload.c_str());
}
