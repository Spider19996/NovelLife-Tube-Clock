#ifndef ELEKSTUBE_MQTT_H
#define ELEKSTUBE_MQTT_H
#include <ConfigItem.h>
#include <ArduinoJson.h>
#include <AsyncMqttClient.h>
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
        CONTROLS,       // The clock, what it shows, its pictures, the LEDs and the matrix
        CONFIGURATION,  // How fast and how often things happen
        NUM_ENTITY_GROUPS,
        NO_ENTITY   // Part of a light. It still has its topic.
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
    bool isConfigured() { return configured; }
    bool isConnected() { return client.connected(); }
    bool hasProblem() { return problem != 0; }
    const char *getShortProblem();     // In a word or two, only ASCII
    uint8_t getProblemCode() { return problemCode; }   // The MQTT standard's, 0 if the broker gave none
    String statusJSON();    // For the web UI's MQTT page

private:
    void onConnect(bool sessionPresent);
    void onDisconnect(AsyncMqttClientDisconnectReason reason);
    void onMessage(char* topic, char* payload, AsyncMqttClientMessageProperties properties, size_t length, size_t index, size_t total_length);

    void publishDiscovery(const char *component, const char *objectId, JsonDocument &doc);
    void publishControl(const char *component, const char *objectId, JsonDocument &doc);
    void describeLight(JsonDocument &doc, const char *name, const char *icon, const String &group, const String &prefix);
    void sendSettingDiscovery(const Setting &setting, JsonDocument &doc);
    void sendClockDiscovery(JsonDocument &doc);
    void handleMessage(const char *topic, const char *message, bool retained);
    void setSetting(const char *topic, const char *value);
    void setConfigItem(BaseConfigItem &item, const char *value);
    void setConfigNumber(BaseConfigItem &item, int value, int min, int max);

    String id;
    char home[40];
    char persistentStateTopic[64];
    char volatileStateTopic[64];
    char availabilityTopic[64];
    char connectedTopic[64];

    bool deviceDescribed = false;   // Whether this round of discovery messages has described the device yet

    const char* powerTopic = "~/set/power";
    const char* screenSaverTopic = "~/set/screen_saver";
    const char* brightnessTopic = "~/set/brightness";
    const char* displayTopic = "~/set/display";

    // The LEDs' pattern, color and brightness as one light
    const char* ledsStateTopic = "~/set/leds_state";
    const char* ledsHSTopic = "~/set/leds_hs";

    // The matrix's color and brightness as one light, which is on while it shows
    const char* matrixStateTopic = "~/set/matrix_state";
    const char* matrixHSTopic = "~/set/matrix_hs";

    // The color and brightness of the weather's text and monochrome icons as one light
    const char* weatherHSTopic = "~/set/weather_hs";

    // The weather, see docs/mqtt.md
    const char* weatherTopic = "~/set/weather";
    static constexpr size_t MAX_WEATHER_MESSAGE = 1024;
    String weatherMessage;  // It can come in pieces

    const char* restartTopic = "~/set/restart";
    const char* faceTintTopic = "~/set/face_tint";
    const char* faceHSTopic = "~/set/face_hs";

    static IRAMPtrArray<const char*> displayStates;

    void broadcastStatus();

    bool configured = false;        // Whether there's a broker to connect to
    const char *problem = 0;        // Why it couldn't connect
    uint8_t problemCode = 0;
    bool reconnect = false;
    uint32_t lastReconnect = 0;
    uint32_t lastHeartbeat = 0;

    AsyncMqttClient client;
};
#endif