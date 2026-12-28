#ifndef ELEKSTUBE_MQTT_H
#define ELEKSTUBE_MQTT_H
#include <ConfigItem.h>
#include <ArduinoJson.h>
#include <FS.h>
#ifdef ASYNC_MQTT_HA_CLIENT
#include <AsyncMqttClient.h>
#else
#include <espMqttClient.h>
#endif
#include "IRAMPtrArray.h"

struct Setting;

class MQTTBroker
{
public:
    static StringConfigItem& getHost() { static StringConfigItem mqtt_host("mqtt_host", 25, ""); return mqtt_host; }
    static IntConfigItem& getPort() { static IntConfigItem mqtt_port("mqtt_port", 1883); return mqtt_port; }
    static StringConfigItem& getUser() { static StringConfigItem mqtt_user("mqtt_user", 25, ""); return mqtt_user; }
    static StringConfigItem& getPassword() { static StringConfigItem mqtt_password("mqtt_password", 25, ""); return mqtt_password; }
    // Seconds without a connection before the Connection entity says so
    static IntConfigItem& getConnectionTimeout() { static IntConfigItem connection_timeout("connection_timeout", 120); return connection_timeout; }

    // The groups of entities that the web UI's MQTT page switches on and off in Home Assistant
    enum EntityGroup : uint8_t {
        // Listed with the device's controls
        CLOCK_LIGHT, CONTENT, LEDS, MATRIX_LIGHT, PICTURES,
        // Listed with its configuration
        CLOCK_FORMAT, DISPLAYS, ANIMATIONS, WEATHER,
        NUM_ENTITY_GROUPS,
        NO_ENTITY   // Part of a light, or set once in the web UI. It still has its topic.
    };

    static BooleanConfigItem *getEntityGroups();   // One for each of the groups

    MQTTBroker();

    // For the settings Home Assistant can change, whether value is one the web UI could set item to. Returns
    // false with the reason if it isn't, and true for any other item, which is left to the caller.
    static bool checkSetting(const char *item, const String &value, String &why);

    bool init(const String& id);
    void connect();
    void checkConnection();
    void sendHeartbeat();
    bool publishState();
    bool sendHADiscoveryMessage();
    void sendFileDiscovery(const String& dir);
    String statusJSON();    // For the web UI's MQTT page

private:
    void onConnect(bool sessionPresent);
#ifdef ASYNC_MQTT_HA_CLIENT
    void onDisconnect(AsyncMqttClientDisconnectReason reason);
    void onMessage(char* topic, char* payload, AsyncMqttClientMessageProperties properties, size_t length, size_t index, size_t total_length);
#else
    void onDisconnect(espMqttClientTypes::DisconnectReason reason);
    void onMessage(const espMqttClientTypes::MessageProperties& properties, const char* topic, const uint8_t*  payload, size_t length, size_t index, size_t total_length);
#endif

    void publishDiscovery(const char *component, const char *objectId, JsonDocument &doc, const char *uniqueId = 0);
    void sendSettingDiscovery(const Setting &setting, JsonDocument &doc);
    void sendClockDiscovery(JsonDocument &doc);
    void setSetting(const char *topic, const char *value);
    void setConfigItem(BaseConfigItem &item, const char *value);
    void setConfigNumber(BaseConfigItem &item, const char *value, int min, int max);
    void setConfigOption(BaseConfigItem &item, const char *value, const char *const *options);
    void setConfigCoordinate(BaseConfigItem &item, const char *value, int min, int max);

    void onFileMessage(const char *path, const uint8_t *payload, size_t length, size_t index, size_t total_length);
    void startFileMessage(const char *path, const uint8_t *payload, size_t length, size_t total_length);
    void publishFileStatus();

    String id;
    char home[40];
    char persistentStateTopic[64];
    char volatileStateTopic[64];
    char availabilityTopic[64];
    char connectedTopic[64];
    char fileStatusTopic[64];

    bool deviceDescribed = false;   // Whether this round of discovery messages has described the device yet

    const char* powerTopic = "~/set/power";
    const char* screenSaverTopic = "~/set/screen_saver";
    const char* brightnessTopic = "~/set/brightness";
    // Not ~/set/screen_saver, the config item's name, because the screen saver switch already uses that
    const char* screenSaverModeTopic = "~/set/screen_saver_mode";
    const char* displayTopic = "~/set/display";

    const char* customDataTopic = "~/set/custom";

    // The LEDs' pattern, color and brightness as one light
    const char* ledsStateTopic = "~/set/leds_state";
    const char* ledsHSTopic = "~/set/leds_hs";

    // The matrix's color and brightness as one light, which is on while it shows
    const char* matrixStateTopic = "~/set/matrix_state";
    const char* matrixHSTopic = "~/set/matrix_hs";

    // A color for the LEDs behind the displays over the pattern, for clocks with others underneath
    const char* backlightHSTopic = "~/set/backlight_hs";
    const char* backlightStateTopic = "~/set/backlight_state";
    const char* backlightBrightnessTopic = "~/set/backlight_brightness";

    const char* underlightHSTopic = "~/set/underlight_hs";
    const char* underlightStateTopic = "~/set/underlight_state";
    const char* underlightBrightnessTopic = "~/set/underlight_brightness";

    const char* restartTopic = "~/set/restart";
    const char* faceTintTopic = "~/set/face_tint";
    const char* faceHSTopic = "~/set/face_hs";

    // ~/files/<upload|delete>/<faces|weather|slides>/<name>
    const char* filesTopic = "~/files/";

    static IRAMPtrArray<const char*> displayStates;

    // The file upload or delete currently being received
    String fileAction;
    String fileDir;
    String fileName;
    const char *fileError = 0;
    fs::File uploadFile;

    void broadcastStatus();
    void removeEntity(const char *component, const char *objectId);

    bool configured = false;        // Whether there's a broker to connect to
    const char *problem = 0;        // Why it couldn't connect
    bool reconnect = false;
    uint32_t lastReconnect = 0;
    uint32_t lastHeartbeat = 0;

#ifdef ASYNC_MQTT_HA_CLIENT
    AsyncMqttClient client;
#else
    espMqttClient client;
#endif
};
#endif