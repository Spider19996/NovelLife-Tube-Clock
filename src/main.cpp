#include <Arduino.h>
#include <new>
#include <esp_wifi.h>
#include <ArduinoJson.h>
#include <SPI.h>
#include <LittleFS.h>
#include <mdns.h>
#include <ESPmDNS.h>
#include <AsyncWiFiManager.h>
#include <EspSNTPTimeSync.h>
#include <sntp_pt.h>
#include <lwip/tcpip.h>
#include <mbedtls/sha256.h>
#include <bootloader_random.h>
#include <esp_ota_ops.h>
#include <esp_rom_crc.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#if defined(DS1302)
#include <EspDS1302TimeSync.h>
#elif defined(RX8025T)
#include <EspRX8025TTimeSync.h>
#elif !defined(NO_RTC)
#include <EspRTCTimeSync.h>
#endif
#include <ConfigItem.h>
#include <EEPROMConfig.h>
#include <ImprovWiFiDevice.h>
#include <eSPI_Menu.h>

#include "TFTs.h"
#include "IPSClock.h"
#include "Backlights.h"
#include "GPIOButton.h"
#include "WSHandler.h"
#include "WSMenuHandler.h"
#include "WSConfigHandler.h"
#include "WSInfoHandler.h"
#include "OpenWeatherMapWeatherService.h"
#include "weather.h"
#include "ScreenSaver.h"
#include "mqttBroker.h"
#include "IRAMPtrArray.h"
#include "Uptime.h"
#include "TLSArena.h"
#include "WiFiWatchdog.h"
#include "ConnectionLog.h"
#include "SettingsBackup.h"
#include "ButtonActions.h"
#include "Language.h"

//#define DEBUG(...) { Serial.println(__VA_ARGS__); }
#ifndef DEBUG
#define DEBUG(...) {  }
#endif

#define SMALL_FONT  2        // font for menus
#define ITEM_FONT   2        // font for menus
#define TITLE_FONT  4        // font for all headings

// Should match what is in the manifest files. Bump version for a release.
IRAMPtrArray<const char*> manifest {
	// Firmware name
#if defined(HARDWARE_PunkCyber_CLOCK)
	"PCBWay RGB Glow Tube Clock Firmware",
#elif defined(HARDWARE_Elekstube_CLOCK)
	"EleksTubeIPS V1 Replacement Firmware",
#elif defined(HARDWARE_Elekstube_CLOCK_V2)
	"EleksTubeIPS V2 Replacement Firmware",
#elif defined(HARDWARE_NovelLife_CLOCK)
	"NovelLife Replacement Firmware",
#elif defined(HARDWARE_NovelLife_SE_CLOCK)
	"NovelLife SE Replacement Firmware",
#elif defined(HARDWARE_SI_HAI_CLOCK)
	"Si Hai Clock Replacement Firmware",
#elif defined(HARDWARE_IPSTube_CLOCK)
	"IPSTube Clock Replacement Firmware",
#elif defined(HARDWARE_IPSTube_DIM_CLOCK)
	"IPSTube Clock With Hardware Dimming, Replacement Firmware",
#elif defined(HARDWARE_MARVELTUBES_CLOCK)
	"Marveltubes Clock Replacement Firmware",
#elif defined(HARDWARE_IPSTube_GEN3_CLOCK)
	"IPSTube Gen3 Clock Replacement Firmware",
#else
	"Unknown clock hardware",
#endif
	// Firmware version, from version.py
	FIRMWARE_VERSION,
	// Hardware chip/variant
#if defined(HARDWARE_MARVELTUBES_CLOCK)
	"ESP32-S2",
#elif defined(HARDWARE_IPSTube_GEN3_CLOCK)
	"ESP32-S3",
#else
	"ESP32",
#endif
	// Device name
	"IPS Clock"
};

String getChipId(void);
void setWiFiAP(bool on);
void infoCallback();
String wifiCallback();
String clockFacesCallback();
String clockCallback();
String mqttCallback();
String weatherCallback();
void setWeatherStatus(bool fetching, const char *problem);
void broadcastUpdate(String msg);
void broadcastUpdate(const BaseConfigItem& item);
void broadcastToWebUI(const BaseConfigItem& item);
void setFace(const char *menuLabel);
void initFacesMenu();
void redrawMenu();

TFTs *tfts = NULL;
eSPIMenu::Menu *menu;
Backlights *backlights = NULL;
IPSClock *ipsClock = NULL;
Weather *weather = NULL;
WeatherService *weatherService = NULL;
ImageUnpacker *imageUnpacker = NULL;

ScreenSaver *screenSaver;

#if defined(BUTTON_MODE_PIN) && defined(BUTTON_RIGHT_PIN) && defined(BUTTON_LEFT_PIN)
#define BUTTON_MENU_PINS
#endif

#if defined(BUTTON_TIME_PIN) && defined(BUTTON_DATE_PIN)
#define BUTTON_DISPLAY_PINS
#endif

// The clock's buttons, in the order of buttonPins
enum ButtonIndex {
#ifdef BUTTON_DISPLAY_PINS
	TIME_BUTTON,
	DATE_BUTTON,
#endif
#ifdef BUTTON_MENU_PINS
	LEFT_BUTTON,
	MODE_BUTTON,
	RIGHT_BUTTON,
#endif
#ifdef BUTTON_POWER_PIN
	POWER_BUTTON,
#endif
	NUM_BUTTONS
};

#if defined(BUTTON_MENU_PINS) || defined(BUTTON_POWER_PIN)
#define HAS_BUTTONS

static const uint8_t buttonPins[NUM_BUTTONS] = {
#ifdef BUTTON_DISPLAY_PINS
	BUTTON_TIME_PIN,
	BUTTON_DATE_PIN,
#endif
#ifdef BUTTON_MENU_PINS
	BUTTON_LEFT_PIN,
	BUTTON_MODE_PIN,
	BUTTON_RIGHT_PIN,
#endif
#ifdef BUTTON_POWER_PIN
	BUTTON_POWER_PIN,
#endif
};

GPIOButton *buttons[NUM_BUTTONS];	// open == high, closed == low
#endif

AsyncWebServer *server = new AsyncWebServer(80);
AsyncWebSocket *ws = new AsyncWebSocket("/ws"); // access at ws://[esp ip]/ws
DNSServer *dns = new DNSServer();
AsyncWiFiManager *wifiManager = new AsyncWiFiManager(server, dns);
TimeSync *timeSync;
#ifndef NO_RTC
DeviceTimeSync *rtcTimeSync;
#endif
MQTTBroker *mqttBroker;

Uptime uptime;

TaskHandle_t wifiManagerTask;
TaskHandle_t clockTask;
TaskHandle_t improvTask;
TaskHandle_t ledTask;
TaskHandle_t commitEEPROMTask;
TaskHandle_t weatherTask;

SemaphoreHandle_t wsMutex;
SemaphoreHandle_t memMutex;
QueueHandle_t weatherQueue;
QueueHandle_t wsPendingQueue;	// Web UI updates from tasks other than async_tcp, see broadcastUpdate()

AsyncWiFiManagerParameter *hostnameParam;
String ssid("EleksTubeIPS");
String mqttId;	// What upstream used as the access point's name, see setup()
String chipId = getChipId();

// Persistent Configuration
#if defined(HARDWARE_PunkCyber_CLOCK)
StringConfigItem hostName("hostname", 63, "punkcyber");
#elif defined(HARDWARE_Elekstube_CLOCK)
StringConfigItem hostName("hostname", 63, "elekstubeips");
#elif defined(HARDWARE_Elekstube_CLOCK_V2)
StringConfigItem hostName("hostname", 63, "elekstubeipsv2");
#elif defined(HARDWARE_NovelLife_CLOCK)
StringConfigItem hostName("hostname", 63, "novellife");
#elif defined(HARDWARE_NovelLife_SE_CLOCK)
StringConfigItem hostName("hostname", 63, "novellifese");
#elif defined(HARDWARE_SI_HAI_CLOCK)
StringConfigItem hostName("hostname", 63, "sihai");
#elif defined(HARDWARE_IPSTube_CLOCK) || defined (HARDWARE_IPSTube_DIM_CLOCK)
StringConfigItem hostName("hostname", 63, "ipstube");
#elif defined(HARDWARE_MARVELTUBES_CLOCK)
StringConfigItem hostName("hostname", 63, "marveltubes");
#elif defined(HARDWARE_IPSTube_GEN3_CLOCK)
StringConfigItem hostName("hostname", 63, "ipstubegen3");
#else
StringConfigItem hostName("hostname", 63, "ipsclock");
#endif

// Set on the Wi-Fi portal's Configure Static WiFi page, see captureStaticAddress(). An empty address means DHCP.
StringConfigItem staticIP("static_ip", 15, "");
StringConfigItem staticGateway("static_gateway", 15, "");
StringConfigItem staticSubnet("static_subnet", 15, "");
StringConfigItem staticDNS1("static_dns1", 15, "");
StringConfigItem staticDNS2("static_dns2", 15, "");
bool staticAddressChanged = false;

StringConfigItem timeServer("time_server", 63, "pool.ntp.org");	// A name or an IP address

// The web UI login, see WebLoginHandler. The clock only asks for it when both are set.
StringConfigItem webUser("web_user", 31, "");
StringConfigItem webPassword("web_password", 63, "");

// Each clock makes up its own, see initFromEEPROM(). Upstream used "secretsauce" on every clock.
StringConfigItem apPassword("ap_password", 63, "");

BooleanConfigItem redactPasswords("redact_passwords", false);

enum WEATHER_MESSAGE {
	WEATHER_UPDATE = 1,
	COORDINATES_UPDATE = 2
};

// Set by any task, acted on by the clock task. Flags rather than a queue so nothing ever waits.
volatile bool mqttPublishRequested = false;
volatile bool mqttDiscoveryRequested = false;

void requestMqttPublish() {
	mqttPublishRequested = true;
}

void requestMqttDiscovery() {
	mqttDiscoveryRequested = true;
}

// LittleFS works out the space in use by walking the whole filesystem, which takes about
// a quarter of a second and holds the filesystem lock. So keep the answer until something
// changes. Anything that writes or removes files must call fsChanged() once it has done so.
static SemaphoreHandle_t fsSpaceMutex;
static volatile bool fsSpaceStale = true;
static size_t fsTotal = 0;
static size_t fsFree = 0;

void fsChanged() {
	fsSpaceStale = true;
}

size_t fsTotalBytes() {
	xSemaphoreTake(fsSpaceMutex, portMAX_DELAY);
	if (fsTotal == 0) {
		fsTotal = LittleFS.totalBytes();	// Never changes
	}
	xSemaphoreGive(fsSpaceMutex);

	return fsTotal;
}

// For the web UI, such as 709 KB or 1.4 MB
String sizeText(size_t bytes) {
	return bytes < 1000000 ? String((bytes + 500) / 1000) + " KB" : String(bytes / 1000000.0, 1) + " MB";
}

size_t fsFreeBytes() {
	size_t total = fsTotalBytes();

	xSemaphoreTake(fsSpaceMutex, portMAX_DELAY);
	if (fsSpaceStale) {
		fsSpaceStale = false;	// Before the walk, so a change made during it isn't lost
		fsFree = total - LittleFS.usedBytes();
	}
	size_t free = fsFree;
	xSemaphoreGive(fsSpaceMutex);

	return free;
}

// Clock config
IRAMPtrArray<BaseConfigItem*> clockSet {
	// Clock
	&IPSClock::getDateFormat(),
	&IPSClock::getTimeOrDate(),
	&IPSClock::getSlideTransition(),
	&IPSClock::getHourFormat(),
	&IPSClock::getLeadingZero(),
	&IPSClock::getFourDigitDisplay(),
	&IPSClock::getDisplayOn(),
	&IPSClock::getDisplayOff(),
	&IPSClock::getClockFace(),
	&IPSClock::getDimming(),
	&IPSClock::getBrightnessConfig(),
	&IPSClock::getTimeZone(),
	0
};
CompositeConfigItem clockConfig("clock", 0, clockSet);

IRAMPtrArray<BaseConfigItem*> ledSet {
    // LEDs
    &Backlights::getLEDPattern(),
    &Backlights::getLEDHue(),
    &Backlights::getLEDSaturation(),
    &Backlights::getLEDValue(),
    &Backlights::getBreathPerMin(),
	&Backlights::getHuePerLed(),
    0
};
CompositeConfigItem ledConfig("leds", 0, ledSet);

// Allocate these on the heap to save some dram space
StringConfigItem *fileSet = new StringConfigItem("file_set", 10, "faces");
StringConfigItem *slidesSet = new StringConfigItem("slide_show", 25, "anime_female");
String *oldSlidesSet = new String("anime_female");
bool reloadSlides = false;	// Unpack the slide show again, e.g. after it was replaced

IRAMPtrArray<BaseConfigItem*> faceSet {
	// Faces
	&IPSClock::getClockFace(),
	&Weather::getIconPack(),
	slidesSet,
	fileSet,
	0
};
CompositeConfigItem facesConfig("faces", 0, faceSet);

IRAMPtrArray<BaseConfigItem*> weatherSet {
    // Weather service
    &WeatherService::getWeatherToken(),
    &WeatherService::getLatitude(),
    &WeatherService::getLongitude(),
    &WeatherService::getUnits(),
	&Weather::getWeatherHue(),
	&Weather::getWeatherSaturation(),
	&Weather::getWeatherValue(),
    0
};
CompositeConfigItem weatherConfig("weather", 0, weatherSet);

IRAMPtrArray<BaseConfigItem*> matrixSet {
    // Screensaver config
	&DigitalRainAnimation::getMatrixSpeed(),
	&DigitalRainAnimation::getMatrixHue(),
	&DigitalRainAnimation::getMatrixSaturation(),
	&DigitalRainAnimation::getMatrixValue(),
	&DigitalRainAnimation::getMatrixHueCycling(),
	&DigitalRainAnimation::getMatrixHueCycleTime(),
	&ScreenSaver::getScreenSaver(),
	&ScreenSaver::getScreenSaverDelay(),
	0
};
CompositeConfigItem matrixConfig("matrix", 0, matrixSet);

IRAMPtrArray<BaseConfigItem*> mqttSet {
    // MQTT service
	&MQTTBroker::getHost(),
	&MQTTBroker::getPort(),
	&MQTTBroker::getUser(),
	&MQTTBroker::getPassword(),
	0
};

CompositeConfigItem mqttConfig("mqtt", 0, mqttSet);

// Global configuration
IRAMPtrArray<BaseConfigItem*> configSetGlobal = {
	&hostName,
	0
};

CompositeConfigItem globalConfig("global", 0, configSetGlobal);

// Settings added in 2.0.3. They are stored after the earlier ones, see upgradeEEPROM().
IRAMPtrArray<BaseConfigItem*> networkSet {
	&staticIP,
	&staticGateway,
	&staticSubnet,
	&staticDNS1,
	&staticDNS2,
	&timeServer,
	0
};

CompositeConfigItem networkConfig("network", 0, networkSet);

IRAMPtrArray<BaseConfigItem*> cycleSet {
	&IPSClock::getDisplayCycle(),
	0
};

CompositeConfigItem cycleConfig("cycle", 0, cycleSet);

// Settings added after 2.0.5, stored after all of those. The web UI and MQTT are never sent the password.
IRAMPtrArray<BaseConfigItem*> webLoginSet {
	&webUser,
	&webPassword,
	0
};

CompositeConfigItem webLoginConfig("web_login", 0, webLoginSet);

// Settings added after 2.0.7. MQTT is never sent the access point's password.
IRAMPtrArray<BaseConfigItem*> accessPointSet {
	&apPassword,
	0
};

CompositeConfigItem accessPointConfig("access_point", 0, accessPointSet);

// Settings added after 2.1.13. Redact passwords.
IRAMPtrArray<BaseConfigItem*> passwordSet {
	&redactPasswords,
	0
};

CompositeConfigItem passwordConfig("passwords", 0, passwordSet);

// Settings added after 2.1.16. Number of LEDs.
IntConfigItem ledCount("led_count", NUM_LEDS);

#ifdef HAS_BUTTONS
// What pressing each button, holding it and pressing it twice do, a ButtonAction each
#define BUTTON_SETTINGS(name, press, hold, twice) { "button_" name, press }, { "button_" name "_hold", hold }, { "button_" name "_twice", twice }
#define NUM_BUTTON_SETTINGS (NUM_BUTTONS * 3)

ByteConfigItem *const buttonSettings = new ByteConfigItem[NUM_BUTTON_SETTINGS] {
#ifdef BUTTON_DISPLAY_PINS
	BUTTON_SETTINGS("time", SHOW_TIME, NO_ACTION, NO_ACTION),
	BUTTON_SETTINGS("date", SHOW_DATE, NO_ACTION, NO_ACTION),
#endif
#ifdef BUTTON_MENU_PINS
	BUTTON_SETTINGS("left", NO_ACTION, NO_ACTION, NO_ACTION),
	BUTTON_SETTINGS("mode", NEXT_DISPLAY, FILE_MENU, NO_ACTION),
	BUTTON_SETTINGS("right", NO_ACTION, NO_ACTION, NO_ACTION),
	BUTTON_SETTINGS("power", START_SCREEN_SAVER, DISPLAYS_ON_OFF, NO_ACTION)
#else
	// With only the one button, switching what's showing is more use than the screen saver
	BUTTON_SETTINGS("power", NEXT_DISPLAY, DISPLAYS_ON_OFF, NO_ACTION)
#endif
};

BaseConfigItem **buttonItems() {
	BaseConfigItem **items = (BaseConfigItem**)heap_caps_malloc(sizeof(BaseConfigItem*) * (NUM_BUTTON_SETTINGS + 1), MALLOC_CAP_32BIT);
	for (int i = 0; i < NUM_BUTTON_SETTINGS; i++) {
		items[i] = &buttonSettings[i];
	}
	items[NUM_BUTTON_SETTINGS] = 0;
	return items;
}

CompositeConfigItem buttonConfig("buttons", 0, buttonItems());
#endif

IRAMPtrArray<BaseConfigItem*> weatherTextSet {
	&Weather::getWeatherText(),
	0
};

CompositeConfigItem weatherTextConfig("weather_style", 0, weatherTextSet);

// Which groups of entities Home Assistant gets, see MQTTBroker::EntityGroup
BaseConfigItem **homeAssistantItems() {
	BaseConfigItem **items = (BaseConfigItem**)heap_caps_malloc(sizeof(BaseConfigItem*) * (MQTTBroker::NUM_ENTITY_GROUPS + 1), MALLOC_CAP_32BIT);
	for (int i = 0; i < MQTTBroker::NUM_ENTITY_GROUPS; i++) {
		items[i] = &MQTTBroker::getEntityGroups()[i];
	}
	items[MQTTBroker::NUM_ENTITY_GROUPS] = 0;
	return items;
}

CompositeConfigItem homeAssistantConfig("home_assistant", 0, homeAssistantItems());

// Whether the clock keeps a connection log, see ConnectionLog.h
BooleanConfigItem logConnections("log_connections", false);

IRAMPtrArray<BaseConfigItem*> diagnosticsSet {
	&logConnections,
	0
};

CompositeConfigItem diagnosticsConfig("diagnostics", 0, diagnosticsSet);

IRAMPtrArray<BaseConfigItem*> faceColorSet {
	&IPSClock::getFaceTint(),
	&IPSClock::getFaceHue(),
	&IPSClock::getFaceSaturation(),
	&IPSClock::getFaceValue(),
	0
};

CompositeConfigItem faceColorConfig("face_color", 0, faceColorSet);

// Not in mqttSet or homeAssistantItems(), as settings have to be added after all those already stored
IRAMPtrArray<BaseConfigItem*> connectionSet {
	&MQTTBroker::getConnectionTimeout(),
	0
};

CompositeConfigItem connectionConfig("connection", 0, connectionSet);

// All configurations
IRAMPtrArray<BaseConfigItem*> configSetRoot {
	&globalConfig,
	&clockConfig,
	&ledConfig,
	&facesConfig,
	&weatherConfig,
	&matrixConfig,
	&mqttConfig,
	&networkConfig,
	&cycleConfig,
	&webLoginConfig,
	&accessPointConfig,
	&passwordConfig,
	&Backlights::getLEDCount(),
	&weatherTextConfig,
#ifdef HAS_BUTTONS
	&buttonConfig,
#endif
	&homeAssistantConfig,
	&diagnosticsConfig,
	&faceColorConfig,
	&connectionConfig,
	0
};

CompositeConfigItem rootConfig("root", 0, configSetRoot);

// Store the configurations in EEPROM
EEPROMConfig config(rootConfig);

void asyncTimeSetCallback(String time) {
	DEBUG(time);
	tfts->setStatus(tr("NTP time received..."));
#ifndef NO_RTC
	rtcTimeSync->enabled(false);
	rtcTimeSync->setDevice();
#endif
}

void asyncTimeErrorCallback(String msg) {
	DEBUG(msg);
#ifndef NO_RTC
	rtcTimeSync->enabled(true);
#endif
}

template<class T>
void onMqttParamsChanged(ConfigItem<T> &item) {
	mqttBroker->init(mqttId);
}

void onTimezoneChanged(ConfigItem<String> &tzItem) {
	timeSync->setTz(tzItem);
	timeSync->sync();
}

void createSSID();
bool updateMdnsHostnameIfRunning(const char* newHostname, const char* instanceName);

template<class T>
void onHostnameChanged(ConfigItem<T> &item) {
	config.commit();
	updateMdnsHostnameIfRunning(hostName.value.c_str(), hostName.value.c_str());
	if (hostnameParam != nullptr) {
		hostnameParam->setValue(hostName.value.c_str());
	}
	if (WiFi.isConnected()) {
		WiFi.disconnect();
	}
	createSSID();
	wifiManager->setAPCredentials(ssid.c_str(), apPassword.value.c_str());
	if (wifiManager->isAP()) {
		WiFi.softAP(ssid.c_str(), apPassword.value.c_str());
	}
	wifiManager->setHostname(hostName.value.c_str());
	wifiManager->connect();
}

// EspSNTPTimeSync::setTz() copies a new time zone over the TZ environment variable, which is only as
// long as the time zone the clock started with. A longer one overwrote the heap, which could restart
// the clock before the new time zone was saved. Make room for the longest the setting holds.
void makeRoomForTimeZone() {
	char room[64];
	memset(room, ' ', sizeof(room) - 1);
	room[sizeof(room) - 1] = 0;
	setenv("TZ", room, 1);
	timeSync->setTz(IPSClock::getTimeZone().value);
}

// EspSNTPTimeSync always asks pool.ntp.org. This switches to the time server setting.
// The SNTP module keeps a pointer to the name, not a copy.
static char sntpServer[64];

void useTimeServer(void *arg) {
	String name = timeServer.value.length() > 0 ? timeServer.value : String("pool.ntp.org");
	pftime_sntp::stop();
	strlcpy(sntpServer, name.c_str(), sizeof(sntpServer));
	pftime_sntp::setservername(0, sntpServer);
	pftime_sntp::init();	// Asks the new server straight away
}

void onTimeServerChanged(ConfigItem<String> &item) {
	tcpip_callback(useTimeServer, NULL);	// The SNTP module must only be used from lwIP's thread once the network is up
}

void onWeatherConfigChanged(ConfigItem<String> &item) {
	uint32_t value = COORDINATES_UPDATE;
	xQueueSend(weatherQueue, &value, 0);
}

void broadcastFSChange() {
	String freeSpace = sizeText(fsFreeBytes());
	String msg = "{\"type\":\"sv.update\",\"value\":{\"fs_free\":\"" + freeSpace + "\",\"fs_size\":\"" + sizeText(fsTotalBytes()) + "\"}}";
	broadcastUpdate(msg);
}

void onFileSetChanged(ConfigItem<String> &item) {
	String msg = "{\"type\":\"sv.update\",\"value\":{\"clock_face\":\""
		 + IPSClock::getClockFace().value
		 + "\""
		 + ",\"weather_icons\":\""
		 + Weather::getIconPack()
		 + "\""
		 + ",\"slide_show\":\""
		 + slidesSet->value
		 + "\","
		 + clockFacesCallback()
		 + "}}";

	broadcastUpdate(msg);
}

// Also called every second while the hue cycles. Only the web UI follows that, publishing the whole
// state to MQTT every second is a lot of work for the clock and fills Home Assistant's history.
// Changes made from the web UI or MQTT are published by the code that makes them.
void onMatrixHueChanged(ConfigItem<int> &item) {
	broadcastToWebUI(item);
}

unsigned long lastDisplayChange = 0;

void onDisplayChanged(ConfigItem<int> &item) {
	lastDisplayChange = millis();	// However it changed, show it for a whole cycle
	tfts->invalidateAllDigits();

	weather->redraw();
}

// Moves on to the next of time, date and weather once the display has been shown for the cycle time.
// Weather is skipped without an API key. The display isn't saved, so the flash isn't written every
// few seconds, and after a restart the clock starts on the one chosen last.
void cycleDisplays() {
	uint8_t seconds = IPSClock::getDisplayCycle().value;
	if (seconds == 0 || millis() - lastDisplayChange < seconds * 1000UL) {
		return;
	}

	IntConfigItem &display = IPSClock::getTimeOrDate();
	if (display.value == IPSClock::TIME) {
		display.value = IPSClock::DATE;
	} else if (display.value == IPSClock::DATE && WeatherService::getWeatherToken().value.length() > 0) {
		display.value = IPSClock::WEATHER;
	} else {
		display.value = IPSClock::TIME;	// After the weather, or from the slide show
	}
	broadcastUpdate(display);
	display.notify();
}

void onBrightnessChanged(ConfigItem<byte> &item) {
	weather->redraw();
}

// Without pictures, there's no slide show to choose, see checkSlides()
static const char *const noSlides = "blank";

bool slidesAvailable() {
	return slidesSet->value != noSlides;
}

template <class T>
void onWeatherColorChanged(ConfigItem<T> &item) {
	weather->redraw();
}

bool menuDrawn = false;

String slidesAvailableJSON() {
	return String("\"slides_available\":\"") + (slidesAvailable() ? "yes" : "no") + "\"";
}

// Sets a setting as the web UI would
void updateValue(int screen, String pair);

void changeSetting(const char *name, const String &value) {
	updateValue(0, String(name) + ":" + value);
}

// Whoever chose it, don't show a slide show that has no pictures
void checkSlides() {
	if (!slidesAvailable()) {
		if (IPSClock::getTimeOrDate().value == IPSClock::SLIDE_SHOW) {
			changeSetting("time_or_date", String(IPSClock::TIME));
		}
		if (IPSClock::getFourDigitDisplay().value == IPSClock::FOUR_WITH_SLIDESHOW) {
			changeSetting("four_digit_display", String(IPSClock::FOUR));
		}
	}
}

#ifdef HAS_BUTTONS
String currentFiles(String &current);

static const char *const offStateNames[] = { "Blank", "Dim", "Matrix" };
static const char *const screenSaverNames[] = { "Blank", "Matrix" };

// The actions that move a setting on to its next value
struct SettingStep {
	uint8_t action;
	bool wraps;			// From max to min and back, otherwise it stops there
	int16_t min;
	int16_t max;
	int16_t step;
	const char *item;
	const char *label;	// Shows the new value, for what can't be seen straight away
	const char *const *names;
};

static const SettingStep settingSteps[] = {
	{ NEXT_DISPLAY, true, IPSClock::TIME, IPSClock::SLIDE_SHOW, 1, "time_or_date" },
	{ PREVIOUS_DISPLAY, true, IPSClock::TIME, IPSClock::SLIDE_SHOW, -1, "time_or_date" },
	{ BRIGHTER, false, 10, 255, 35, "brightness_config" },
	{ DIMMER, false, 10, 255, -35, "brightness_config" },
	{ NEXT_LED_PATTERN, true, Backlights::dark, Backlights::num_patterns - 1, 1, "led_pattern" },
	{ NEXT_LED_COLOR, true, 0, 255, 16, "led_hue" },
	{ LEDS_BRIGHTER, false, 0, 255, 32, "led_value" },
	{ LEDS_DIMMER, false, 0, 255, -32, "led_value" },
	{ NEXT_DIGITS, true, IPSClock::SIX, IPSClock::FOUR_WITH_SLIDESHOW, 1, "four_digit_display" },
	{ NEXT_HOUR_FORMAT, true, 0, 1, 1, "hour_format" },
	{ NEXT_LEADING_ZERO, true, 0, 1, 1, "leading_zero" },
	{ NEXT_DATE_FORMAT, true, IPSClock::EURO, IPSClock::ISO, 1, "date_format" },	// Not EURO_DOTS, which looks like EURO
	{ NEXT_OFF_STATE, true, IPSClock::BLANK, IPSClock::MATRIX, 1, "dimming", "Off state", offStateNames },
	{ NEXT_SCREEN_SAVER, true, ScreenSaver::BLANK, ScreenSaver::MATRIX, 1, "screen_saver", "Screen saver", screenSaverNames },
	{ NEXT_MATRIX_COLOR, true, 0, 255, 16, "matrix_hue" }
};

void stepSetting(const SettingStep &step) {
	BaseConfigItem *item = rootConfig.get(step.item);
	String json = item->toJSON();
	bool isSwitch = json == "true" || json == "false";
	int value = isSwitch ? json == "true" : json.toInt();

	do {
		value += step.step;
		if (value > step.max) {
			value = step.wraps ? step.min : step.max;
		} else if (value < step.min) {
			value = step.wraps ? step.max : step.min;
		}
		// Not the LEDs' test pattern, nor the slide show if there isn't one
	} while ((item == &Backlights::getLEDPattern() && value == Backlights::test)
		|| (!slidesAvailable() && ((item == &IPSClock::getTimeOrDate() && value == IPSClock::SLIDE_SHOW)
			|| (item == &IPSClock::getFourDigitDisplay() && value == IPSClock::FOUR_WITH_SLIDESHOW))));

	changeSetting(step.item, isSwitch ? String(value ? "true" : "false") : String(value));
	if (step.label != 0) {
		tfts->setStatus(tr(step.label) + ": " + tr(step.names[value]));
	}
}

// Switches a setting between off and what it was before, or usual if that isn't known
void switchSetting(ByteConfigItem &item, byte off, byte usual, byte &previous) {
	if (item.value != off) {
		previous = item.value;
		changeSetting(item.name, String(off));
	} else {
		changeSetting(item.name, String(previous != off ? previous : usual));
	}
}

// Uses the next or previous clock face, or weather icons or slide show if they're showing
void stepFile(bool next) {
	String current;
	String dirName = currentFiles(current);
	String first, last, before, after;
	bool found = false;

	fs::File dir = LittleFS.open(dirName);
	for (String path = dir.getNextFileName(); path.length() > 0; path = dir.getNextFileName()) {
		String name = path.substring(dirName.length() + 1, path.lastIndexOf(".tar.gz"));
		if (name == noSlides) {
			continue;
		}
		if (first.length() == 0) {
			first = name;
		}
		if (name == current) {
			found = true;
			before = last;
		} else if (found && after.length() == 0) {
			after = name;
		}
		last = name;
	}
	dir.close();

	String chosen = next ? (after.length() > 0 ? after : first) : (before.length() > 0 ? before : last);
	if (chosen.length() > 0) {
		setFace(chosen.c_str());
	}
}

void closeMenu() {
	tfts->invalidateAllDigits();
	menuDrawn = false;
	weather->redraw();
}

void doButtonAction(uint8_t action) {
	static byte previousCycle = 0;

	switch (action) {
		case SHOW_TIME:
		case SHOW_DATE:
		case SHOW_WEATHER:
		case SHOW_SLIDES:
			if (action != SHOW_SLIDES || slidesAvailable()) {
				changeSetting("time_or_date", String(action - SHOW_TIME + IPSClock::TIME));
			}
			break;
		case CYCLE_ON_OFF:
			switchSetting(IPSClock::getDisplayCycle(), 0, 10, previousCycle);
			tfts->setStatus(tr(IPSClock::getDisplayCycle().value != 0 ? "Cycle: On" : "Cycle: Off"));
			break;
		case FILE_MENU:
#ifdef BUTTON_MENU_PINS
			tfts->clear();
			initFacesMenu();
			menu->show();
			tfts->getSprite().pushSprite(0, 0);
			menuDrawn = true;
#endif
			break;
		case NEXT_FILE:
		case PREVIOUS_FILE:
			stepFile(action == NEXT_FILE);
			break;
		case START_SCREEN_SAVER:
			screenSaver->start();
			break;
		case LEDS_ON_OFF:
			switchSetting(Backlights::getLEDPattern(), Backlights::dark, Backlights::rainbow, Backlights::lastPattern);
			break;
		case NEXT_UNITS:
			changeSetting("units", WeatherService::getUnits().value == "metric" ? "imperial" : "metric");
			break;
		case FETCH_WEATHER:
			changeSetting("get_weather", "");
			break;
		case SHOW_ADDRESS:
			tfts->setStatus(wifiManager->isAP() ? WiFi.softAPIP().toString() : WiFi.localIP().toString());
			break;
		default:
			for (const SettingStep &step : settingSteps) {
				if (step.action == action) {
					stepSetting(step);
				}
			}
			break;
	}
}

#ifdef BUTTON_MENU_PINS
static uint8_t menuButton = MODE_BUTTON;	// The one that opened the menu
#endif

void onButtonEvent(uint8_t button, Button::Event evt) {
	// Any event will reset the screensaver timer, which will turn it off if it was visible
	bool screenSaverWasOn = screenSaver->reset();

	if (ipsClock->isPoweredOff()) {
		// Home Assistant turned the displays off. Any button turns it back on, and that is all.
		ipsClock->setPower(true);
		return;
	}

	if (screenSaverWasOn && ipsClock->clockOn()) {
		// If the screen saver was running (and visible), any button any event cancels it and that is all
		return;
	}

	uint8_t gesture = evt == Button::long_press ? 1 : evt == Button::double_click ? 2 : 0;
	uint8_t action = buttonSettings[button * 3 + gesture].value;

	if (action == DISPLAYS_ON_OFF) {
		// Screensaver isn't running or clock is off, set on/off override and exit
		ipsClock->overrideUntilNextChange();
		return;
	}

	if (!ipsClock->clockOn()) {
		// Otherwise, if the clock is off, any event turns it on for 10 seconds
		ipsClock->setOnOverride();
		return;
	}

	// Now we know the clock is on so we can do more interactive stuff...
#ifdef BUTTON_MENU_PINS
	// ... like the menu. Whatever the buttons do otherwise, three work it, and holding any closes it.
	if (menuDrawn) {
#ifdef BUTTON_DISPLAY_PINS
		// The buttons are in a row, so the one that opened the menu chooses and the ones beside it move. At
		// the end of the row, the one at the other end stands in for the one that's missing.
		uint8_t chooseButton = menuButton;
		uint8_t upButton = (menuButton + NUM_BUTTONS - 1) % NUM_BUTTONS;
		uint8_t downButton = (menuButton + 1) % NUM_BUTTONS;
#else
		uint8_t chooseButton = MODE_BUTTON;
		uint8_t upButton = LEFT_BUTTON;
		uint8_t downButton = RIGHT_BUTTON;
#endif
		if (evt == Button::long_press) {
			closeMenu();
		} else if (button == chooseButton) {
			setFace(menu->getSelectedText());
			tfts->fillScreen(TFT_BLACK);
			closeMenu();
		} else if (button == upButton || button == downButton) {
			if (button == upButton) {
				menu->up();
			} else {
				menu->down();
			}
			tfts->getSprite().pushSprite(0, 0);
		}
		return;
	}

	menuButton = button;	// In case this opens it
#endif

	doButtonAction(action);
}
#endif

// The buttons are read even while the weather is fetched and the displays can't be drawn, see
// clockTaskFn(), and what was pressed is acted on afterwards, so presses aren't lost
struct ButtonEvent {
	uint8_t button;
	Button::Event event;
};

#ifdef HAS_BUTTONS
ButtonEvent buttonEvents[8];
uint8_t buttonEventCount = 0;

void queueButtonEvent(uint8_t button, Button::Event evt) {
	if (buttonEventCount < sizeof(buttonEvents) / sizeof(buttonEvents[0])) {
		buttonEvents[buttonEventCount++] = { button, evt };
	}
}

void readButtons() {
	for (uint8_t i = 0; i < NUM_BUTTONS; i++) {
		// Only wait for a second click if there's something for it to do
		buttons[i]->detectDoubleClicks(!menuDrawn && buttonSettings[i * 3 + 2].value != NO_ACTION);
		buttons[i]->getEvent();
	}
}
#endif

// Fast enough for the buttons and the matrix animation, which runs at up to 50 frames a second
#define DEFAULT_MAIN_SLEEP (pdMS_TO_TICKS(10))

// Only sends commands when the state needs to change. Claims the displays because other tasks can show status messages.
void setDisplaysEnabled(bool enabled) {
	if (tfts->isEnabled() != enabled) {
		tfts->claim();
		if (enabled) {
			tfts->enableAllDisplays();
		} else {
			tfts->disableAllDisplays();
		}
		tfts->release();
	}
}

// Whether the displays show the matrix, as the screen saver or outside the Display On hours
bool matrixShowing() {
	if (ipsClock->isPoweredOff()) {
		return false;
	}
	return ipsClock->clockOn() ? screenSaver->isOn() && screenSaver->isMatrix() : ipsClock->getDimming() == IPSClock::MATRIX;
}

void runMatrixAnimation() {
	setDisplaysEnabled(true);	// e.g. the screen saver was just switched from blank to matrix
	tfts->setShowDigits(IPSClock::getTimeOrDate());
	tfts->setDimming(ipsClock->getBrightness());
	tfts->animateRain();
	tfts->invalidateAllDigits();
	weather->redraw();	// So the rain doesn't stay on the weather when it stops
}

// Set by the weather task when TLS has had the display buffer, see weatherTaskFn(), and when unpacking
// images has, see ImageUnpacker
volatile bool displayBufferLent = false;

// Everything that draws, which uses the display buffer. Only call it holding memMutex.
void updateDisplays() {
	if (displayBufferLent) {
		displayBufferLent = false;
		tfts->invalidateAllDigits();
		weather->redraw();
		if (menuDrawn) {
			redrawMenu();
		}
	}

#ifdef HAS_BUTTONS
	for (uint8_t i = 0; i < buttonEventCount; i++) {
		onButtonEvent(buttonEvents[i].button, buttonEvents[i].event);
	}
	buttonEventCount = 0;
#endif

	checkSlides();

	if (tfts->checkStatus()) {
		weather->redraw();	// To get rid of the status message
	}

	if (ipsClock->isPoweredOff()) {
		if (menuDrawn) {
			menuDrawn = false;
			tfts->invalidateAllDigits();
			weather->redraw();
		}
		setDisplaysEnabled(false);
		return;
	}

	if (menuDrawn) {
		return;
	}

	ipsClock->setBrightness(ipsClock->getBrightnessConfig());

	if ((ipsClock->getDimming() == IPSClock::MATRIX) && !ipsClock->clockOn()) {
		runMatrixAnimation();
	} else if (ipsClock->clockOn() && screenSaver->isOn()) {
		if (screenSaver->isMatrix()) {
			runMatrixAnimation();
		} else {
			setDisplaysEnabled(false);
		}
	} else {
		// Dim is still showing, so keeps cycling. Blank isn't, so waits for the displays to come on
		if (ipsClock->clockOn() || (ipsClock->getDimming() == IPSClock::DIM)) {
			cycleDisplays();
		}

		tfts->setShowDigits(IPSClock::getTimeOrDate());
		if (reloadSlides || slidesSet->value != *oldSlidesSet) {
			reloadSlides = false;
			slidesSet->value = imageUnpacker->unpackImages("/ips/slides/", "/ips/slides_cache", *slidesSet, *oldSlidesSet);
			slidesSet->put();
			broadcastUpdate(*slidesSet);
			broadcastUpdate("{\"type\":\"sv.update\",\"value\":{" + slidesAvailableJSON() + "}}");
			broadcastFSChange();
			*oldSlidesSet = slidesSet->value;
			tfts->claim();
			tfts->invalidateAllDigits();
			tfts->release();
		}
		weather->checkIconPack();
		ipsClock->checkIconPack();

		switch (IPSClock::getTimeOrDate().value) {
			case IPSClock::WEATHER:
				if (ipsClock->clockOn() || (ipsClock->getDimming() == IPSClock::DIM)) {
					weather->loop(ipsClock->getBrightness());
				} else {
					setDisplaysEnabled(false);
				}
				break;
			case IPSClock::SLIDE_SHOW:
				// drop through
			default:
#ifndef NO_RTC
				if (timeSync->initialized() || rtcTimeSync->initialized()) {
#else
				if (timeSync->initialized()) {
#endif
					ipsClock->loop();
					if (ipsClock->getFourDigitDisplay() == IPSClock::FOUR_WITH_WEATHER && IPSClock::getTimeOrDate().value == IPSClock::TIME) {
						weather->drawSingleDay(ipsClock->getBrightness(), 0, 0);
					}
				}
				break;
		}
	}
}

// An RTC with a flat battery forgets the time whenever the clock is unplugged, and says so, so its time isn't
// used and the clock waits for NTP or the setup page before it can show the time. This says why.
static const char *const rtcBatteryText = "Check RTC battery";

// The same, for one display among the access point's statuses. Whole, "RTC battery" is a pixel too wide for
// the bigger text.
static const char *const rtcBatteryLabel = "Check";
static const char *const rtcBatteryValue = "RTC\nbattery";

bool waitingForTimeWithFlatRTCBattery() {
#ifndef NO_RTC
	return rtcTimeSync->lostPower() && !timeSync->initialized() && !rtcTimeSync->initialized();
#else
	return false;
#endif
}

// While the clock waits for the time, and once more when it comes, as on most networks that's only a few
// seconds later. Not over any other status, such as the address the clock connected with. The access point
// has its own statuses, and adds this one to them while the clock waits, see showAccessPoint().
void showRTCBattery() {
#ifndef NO_RTC
	static bool shownWithTime = false;

	if (shownWithTime || !rtcTimeSync->lostPower() || wifiManager->isAP() || tfts->hasStatus()) {
		return;
	}

	shownWithTime = timeSync->initialized() || rtcTimeSync->initialized();
	tfts->setStatus(tr(rtcBatteryText));
#endif
}

// While the access point is on, its name, password and address are in the status line, each on a display of
// its own, so whoever can see the clock can join it and find the setup page. If the clock tried to join a
// network and failed, why is on the next display, and then why the time isn't showing if the RTC's battery
// may be flat. The address is for when the setup page doesn't open by itself, as often happens on iPhones.
// They're shown again before they expire, so the digits aren't redrawn.
void showAccessPoint() {
	static unsigned long lastShown = 0;

	// Less than the 6 s a status with a label lasts, so it's replaced before it goes
	if (wifiManager->isAP() && millis() - lastShown >= 5000) {
		lastShown = millis();

		// The ID from createSSID() on a line of its own, so the name fits the bigger text
		String name = ssid.substring(0, ssid.length() - 4) + "\n" + ssid.substring(ssid.length() - 4);

		// Split after the second dot, so it fits the bigger text. Whole, it's 2 pixels too wide.
		String address = WiFi.softAPIP().toString();
		int dot = address.indexOf('.', address.indexOf('.') + 1);
		if (dot > 0) {
			address = address.substring(0, dot + 1) + "\n" + address.substring(dot + 1);
		}

		String labels[] = { tr("WiFi network"), tr("WiFi password"), tr("Setup page"), tr("WiFi problem"), tr(rtcBatteryLabel) };
		String battery = tr(rtcBatteryValue);
		TFTs::DisplayStatus statuses[5] = {
			{ labels[0].c_str(), name.c_str(), false },
			{ labels[1].c_str(), apPassword.value.c_str(), true },
			{ labels[2].c_str(), address.c_str(), false },
		};
		uint8_t count = 3;

		const char *problem = wifiManager->connectProblem();
		String text;
		if (problem != NULL) {
			// Split at the first space, so the words stay whole in the bigger text
			text = tr(problem);
			text.setCharAt(text.indexOf(' '), '\n');
			statuses[count++] = { labels[3].c_str(), text.c_str(), false };
		}

		// Why the displays don't show the time, see showRTCBattery()
		if (waitingForTimeWithFlatRTCBattery()) {
			statuses[count++] = { labels[4].c_str(), battery.c_str(), false };
		}

		tfts->setStatus(statuses, count);
	}
}

void clockTaskFn(void *pArg) {
	TickType_t toSleep = DEFAULT_MAIN_SLEEP;

	imageUnpacker = new ImageUnpacker();

	weatherService = new OpenWeatherMapWeatherService();
	WeatherService::getLatitude().setCallback(onWeatherConfigChanged);
	WeatherService::getLongitude().setCallback(onWeatherConfigChanged);
	WeatherService::getWeatherToken().setCallback(onWeatherConfigChanged);
	WeatherService::getUnits().setCallback(onWeatherConfigChanged);

	weather = new Weather(weatherService);
	weather->setImageUnpacker(imageUnpacker);
	weather->setTimeSync(timeSync);
	Weather::getWeatherHue().setCallback(onWeatherColorChanged);
	Weather::getWeatherSaturation().setCallback(onWeatherColorChanged);
	Weather::getWeatherValue().setCallback(onWeatherColorChanged);
	Weather::getWeatherText().setCallback(onWeatherColorChanged);
	IPSClock::getDateFormat().setCallback(onWeatherColorChanged);	// The weather shows it too

	fileSet->setCallback(onFileSetChanged);

	DigitalRainAnimation::getMatrixHue().setCallback(onMatrixHueChanged);

	ipsClock = new IPSClock();
	ipsClock->init();
	ipsClock->setImageUnpacker(imageUnpacker);
	ipsClock->setTimeSync(timeSync);
	ipsClock->getTimeOrDate().setCallback(onDisplayChanged);
	ipsClock->getBrightnessConfig().setCallback(onBrightnessChanged);

	*oldSlidesSet = slidesSet->value;

	// A restore only saved which clock face, weather icons or slide show to use, so unpack them, see SettingsBackup
	String restoredSets = SettingsBackup::takeChangedFileSets();
	if (restoredSets.indexOf("faces") >= 0) {
		ipsClock->reloadClockFace();
	}
	if (restoredSets.indexOf("weather") >= 0) {
		weather->reloadIconPack();
	}
	if (restoredSets.indexOf("slides") >= 0) {
		reloadSlides = true;
	}

	screenSaver = new ScreenSaver();

#ifdef HAS_BUTTONS
	for (uint8_t i = 0; i < NUM_BUTTONS; i++) {
		buttons[i] = new GPIOButton(buttonPins[i], false);
		buttons[i]->setCallback([i](const Button *button, Button::Event evt) { queueButtonEvent(i, evt); });
	}
#endif

	screenSaver->reset();

	mqttBroker->init(mqttId);

	uint32_t lastMqttPublish = 0;
	uint8_t wasLit = 0;

	while (true) {
		vTaskDelay(toSleep);

		// Discovery and publishing the state take a few K, so they are tried again later if the weather
		// is being fetched. Publish at most once a second so that something that changes quickly, like
		// matrix hue cycling, can't run the heap out.
		if (mqttDiscoveryRequested) {
			mqttDiscoveryRequested = false;
			if (!mqttBroker->sendHADiscoveryMessage()) {
				mqttDiscoveryRequested = true;
			}
		}

		if (mqttPublishRequested && millis() - lastMqttPublish >= 1000) {
			mqttPublishRequested = false;
			lastMqttPublish = millis();
			if (!mqttBroker->publishState()) {
				mqttPublishRequested = true;
			}
		}

		uptime.loop();
		ipsClock->updateSchedule();

		// So Home Assistant knows when a button or the Display On hours turn the clock on or off, or a button
		// starts or stops the screen saver
		uint8_t lit = ipsClock->isLit() | ipsClock->ledsOn() << 1 | screenSaver->isOn() << 2 | matrixShowing() << 3;
		if (lit != wasLit) {
			wasLit = lit;
			requestMqttPublish();
		}
		showAccessPoint();
		showRTCBattery();
#ifdef HAS_BUTTONS
		readButtons();
#endif

		// Memory is an issue if the displays need a .gz.tar file unpacked and the weather task
		// retrieves the forecast at the same time. Also reading images from flash while the weather
		// is fetched over TLS slows both down so much that the task watchdog fires. And while it's
		// fetched, TLS has the display buffer. So the displays wait until it's done, but the buttons
		// and MQTT carry on.
		if (xSemaphoreTake(memMutex, 0) == pdTRUE) {
			updateDisplays();
			xSemaphoreGive(memMutex);
		}

		mqttBroker->checkConnection();
	}
}

#define DEFAULT_WEATHER_SLEEP (pdMS_TO_TICKS(15 * 60 * 1000))
#define FIRST_WEATHER_UPTIME (30 * 1000UL)	// ms

#ifdef USE_DMA
#error "Wait for the last DMA transfer before lending the display buffer to TLS in weatherTaskFn()"
#endif

// How fetching the weather is going, for the web UI's Weather page
static volatile bool weatherFetching = false;
static const char *volatile weatherProblem = NULL;
static volatile time_t weatherUpdated = 0;

String weatherStatusJSON() {
	String status;
	if (weatherFetching) {
		status = "<b class=status-busy>Fetching...</b>";	// Also greys out the button, see theme.css
	} else if (weatherProblem != NULL) {
		status = String("<b class=status-off>Failed</b>, ") + weatherProblem;
	} else if (weatherUpdated != 0) {
		time_t updated = weatherUpdated;
		struct tm local;
		char text[8];
		localtime_r(&updated, &local);
		snprintf(text, sizeof(text), "%02u:%02u", (uint8_t)local.tm_hour, (uint8_t)local.tm_min);
		status = String("<b class=status-on>Up to date</b>, fetched at ") + text;
	} else {
		status = "<b>Not fetched yet</b>";
	}
	status.replace("'", "&#39;");
	return "\"weather_status\":\"" + status + "\"";
}

void setWeatherStatus(bool fetching, const char *problem) {
	weatherProblem = problem;
	weatherFetching = fetching;
	broadcastUpdate("{\"type\":\"sv.update\",\"value\":{" + weatherStatusJSON() + "}}");
}

void weatherTaskFn(void *pArg) {
	TickType_t toSleep = DEFAULT_WEATHER_SLEEP;
	bool lendDisplayBuffer = true;
	while (true) {
		// Read from weatherQueue. Wait at most 'toSleep' ticks.
		uint32_t value;
		BaseType_t result = xQueueReceive(weatherQueue, &value, toSleep);

		if (result == pdTRUE) {
			setWeatherStatus(true, NULL);
			if (value == COORDINATES_UPDATE) {	// Location coordinates changed
				DEBUG("Weather task sleeping 30 seconds");
				value = 0;
				delay(30000);	// In case user is changing latitude and longitude, i.e. wait for both to possibly change
			} else if (value == WEATHER_UPDATE) {
				value = 0;
				delay(5000);	// Give memory some time to free
			}
			DEBUG("Weather task getting right to it");
		}

		// Drain the queue of any pending messages
		while (xQueueReceive(weatherQueue, &value, 0) == pdTRUE);

		DEBUG("Trying to get weather info");

		toSleep = DEFAULT_WEATHER_SLEEP;
		if ((WiFi.status() == WL_CONNECTED) && !wifiManager->isAP()) {
			if (WeatherService::getWeatherToken().value.length() == 0) {
				setWeatherStatus(false, "there's no API key");
				continue;	// Setting a key wakes this task, see onWeatherConfigChanged()
			}

			// Not on top of starting up, or of browsers reconnecting after a restart. Read once, since if it
			// passed 30 s between two reads, the subtraction would wrap round to over an hour's sleep.
			unsigned long uptime = millis();
			if (uptime < FIRST_WEATHER_UPTIME) {
				toSleep = pdMS_TO_TICKS(FIRST_WEATHER_UPTIME - uptime);
				continue;
			}

			if (!WeatherService::timeIsSet()) {
				// NTP usually answers within a few seconds of connecting
				setWeatherStatus(false, "the clock doesn't know the date yet");
				toSleep = pdMS_TO_TICKS(10000);
				continue;
			}

			setWeatherStatus(true, NULL);

			// Memory is an issue if the clock task decides to unpack a .gz.tar file
			// and this task tries to retrieve the forecast at the same time.
			xSemaphoreTake(memMutex, portMAX_DELAY);
			// The displays aren't drawn while this holds memMutex, so TLS can have their buffer, the
			// biggest block of memory the clock has. Transfers to the displays aren't DMA, so they've finished.
			if (lendDisplayBuffer) {
				TLSArena::begin(StaticSprite::output_buffer, sizeof(StaticSprite::output_buffer));
			}
			bool gotWeather = weatherService->getWeatherInfo();
			if (lendDisplayBuffer) {
				// Never seen, but if TLS kept some of the buffer, it mustn't end up in a later loan too
				if (!TLSArena::end()) {
					DEBUG("TLS didn't give back all of the display buffer, so it won't be lent again");
					lendDisplayBuffer = false;
				}
				displayBufferLent = true;
			}
			xSemaphoreGive(memMutex);
			weather->redraw();	// Even a failed update can have changed part of the forecast
			if (gotWeather) {
				weatherUpdated = time(nullptr);
			}
			setWeatherStatus(false, gotWeather ? NULL : weatherService->getProblem());
			if (!gotWeather) {
				DEBUG("Failed to get weather");
				toSleep = pdMS_TO_TICKS(180000);	// Try again in 3 minutes
			}
		} else {
			setWeatherStatus(false, wifiManager->isAP() ? "the clock's access point is on" : "the clock isn't connected to Wi-Fi");
		}

//		Serial.printf("Weather task going back to sleep for %d ticks\n", toSleep);
	}
}

String getChipId(void)
{
  uint8_t macid[6];
  esp_efuse_mac_get_default(macid);
  String chipId = String((uint32_t)(macid[5] + (((uint32_t)(macid[4])) << 8) + (((uint32_t)(macid[3])) << 16)), HEX);
  chipId.toUpperCase();
  return chipId;
}

void createSSID() {
	// Unique enough from the end of the MAC address, and short enough to read off the displays
	uint8_t macid[6];
	esp_efuse_mac_get_default(macid);
	char name[16];
	snprintf(name, sizeof(name), "%.11s%02X%02X", hostName.value.c_str(), macid[4], macid[5]);
	ssid = name;
}

IRAMPtrArray<const char*> items {
	WSMenuHandler::clockMenu,
	WSMenuHandler::ledsMenu,
	WSMenuHandler::facesMenu,
	WSMenuHandler::weatherMenu,
#ifdef HAS_BUTTONS
	WSMenuHandler::buttonsMenu,
#endif
	WSMenuHandler::matrixMenu,
	WSMenuHandler::mqttMenu,
	WSMenuHandler::networkMenu,
	WSMenuHandler::backupMenu,
	WSMenuHandler::infoMenu,
	0
};

WSMenuHandler wsMenuHandler(items);
WSConfigHandler wsClockHandler(rootConfig, "clock", clockCallback);
WSConfigHandler wsLEDHandler(rootConfig, "leds");
WSConfigHandler wsFacesHandler(rootConfig, "faces", clockFacesCallback);
const char *weatherExcludes[] = { "weather_token", 0 };	// See weatherCallback()
WSConfigHandler wsWeatherHandler(rootConfig, "weather", weatherCallback, weatherExcludes);
WSConfigHandler wsMatrixHandler(rootConfig, "matrix");
const char *mqttExcludes[] = { "mqtt_password", 0 };	// See mqttCallback()
WSConfigHandler wsMqttHandler(rootConfig, "mqtt", mqttCallback, mqttExcludes);
WSConfigHandler wsNetworkHandler(rootConfig, "network", wifiCallback);
WSInfoHandler wsInfoHandler(infoCallback);

#ifdef HAS_BUTTONS
// Sent as an update, which an app.html from before there was a Buttons page takes as well
class WSButtonsHandler : public WSHandler {
public:
	virtual void handle(AsyncWebSocketClient *client, char *data) {
		client->text("{\"type\":\"sv.update\",\"value\":{" + buttonConfig.toJSON(true) + "}}");
	}
};

WSButtonsHandler wsButtonsHandler;
#endif

// Order of this needs to match the numbers in WSMenuHandler.cpp
IRAMPtrArray<WSHandler*> wsHandlers {
	&wsMenuHandler,
	&wsClockHandler,
	&wsLEDHandler,
	&wsFacesHandler,
	&wsMqttHandler,
	&wsInfoHandler,
	&wsNetworkHandler,
	&wsWeatherHandler,
	&wsMatrixHandler,
	NULL,	// 9 sets a value
	NULL,	// Backup
#ifdef HAS_BUTTONS
	&wsButtonsHandler,
#endif
	NULL
};


void infoCallback() {
	wsInfoHandler.setSsid(ssid);
	wsInfoHandler.setMqttId(mqttId);
	wsInfoHandler.setDescription(manifest[0]);
	wsInfoHandler.setRevision(manifest[1]);
	wsInfoHandler.setUptime(uptime.uptime());

#ifndef NO_RTC
	const char* rtcState = rtcTimeSync->lostPower() ? "Check battery" : rtcTimeSync->getStats().lastFailedMessage.c_str();
	DEBUG(rtcState);

	wsInfoHandler.setRTCState(rtcState);
#endif
	wsInfoHandler.setFSSize(sizeText(fsTotalBytes()));
	wsInfoHandler.setFSFree(sizeText(fsFreeBytes()));
	TimeSync::SyncStats &syncStats = timeSync->getStats();

	wsInfoHandler.setFailedCount(syncStats.failedCount);
	wsInfoHandler.setLastFailedMessage(syncStats.lastFailedMessage);
	wsInfoHandler.setLastUpdateTime(syncStats.lastUpdateTime);
	wsInfoHandler.setHostname(hostName);
}

/*
 * The web socket library isn't thread safe. If another task sends while async_tcp is handling an
 * ack for the same client, the client's message queue gets corrupted and the clock crashes. So
 * messages from other tasks, e.g. the clock task, are queued and sent by async_tcp, see wsHandler().
 */
void broadcastUpdate(String msg) {
	if (strcmp(pcTaskGetName(NULL), "async_tcp") != 0) {
		String *pending = new (std::nothrow) String(msg);
		if (pending != NULL && xQueueSend(wsPendingQueue, &pending, 0) != pdTRUE) {
			delete pending;	// Queue is full
		}
		return;
	}

	xSemaphoreTake(wsMutex, portMAX_DELAY);

    ws->textAll(msg);

	xSemaphoreGive(wsMutex);
}

// Only call this on async_tcp
void sendPendingUpdates() {
	String *pending;

	while (xQueueReceive(wsPendingQueue, &pending, 0) == pdTRUE) {
		broadcastUpdate(*pending);
		delete pending;
	}
}

void broadcastUpdate(const BaseConfigItem& item) {
	broadcastToWebUI(item);

	requestMqttPublish();
}

void broadcastToWebUI(const BaseConfigItem& item) {
	JsonDocument doc;
	JsonObject root = doc.to<JsonObject>();

	root["type"] = "sv.update";

	JsonVariant value = root["value"].to<JsonObject>();
	String rawJSON = item.toJSON();	// This object needs to hang around until we are done serializing.
	value[item.name] = serialized(rawJSON.c_str());

	String json;
	serializeJson(root, json);
	broadcastUpdate(json);
}

// The web UI is only told whether there's a password, never what it is
const char *passwordPlaceholder = "********";

String passwordJSON(const StringConfigItem &password) {
	if (redactPasswords.value) {
		return String("\"") + password.name + "\":\"" + (password.value.length() > 0 ? passwordPlaceholder : "") + "\"";
	} else {
		return String("\"") + password.name + "\":\"" + password.value + "\"";
	}
}

String webLoginJSON() {
	return "\"web_user\":" + webUser.toJSON() + "," + passwordJSON(webPassword);
}

// Refuses anything a login couldn't match. Stored settings stop at the first character that isn't
// ASCII, so a password would stop matching after a restart, and the web UI's user goes in the
// browser's login header, which can't carry every character.
bool validLogin(const StringConfigItem &item, const String &value) {
	if (value.length() > item.maxSize) {
		return false;
	}

	for (int i = 0; i < value.length(); i++) {
		char c = value[i];
		if (&item == &webUser ? !isalnum((unsigned char)c) && strchr("._-@", c) == NULL : c < ' ' || c > '~') {
			return false;
		}
	}

	return true;
}

void setWebLogin(StringConfigItem &item, const String &value) {
	bool changed = validLogin(item, value) && value != item.value;
	if (changed) {
		item = value;
		item.put();
	}

	broadcastUpdate("{\"type\":\"sv.update\",\"value\":{" + webLoginJSON() + "}}");	// Also puts back anything refused

	// Web sockets are only checked when they connect, so ones opened before the login was set or
	// changed must connect again with it
	if (changed && webUser.value.length() > 0 && webPassword.value.length() > 0) {
		xSemaphoreTake(wsMutex, portMAX_DELAY);
		ws->closeAll();
		xSemaphoreGive(wsMutex);
	}
}

// For the MQTT password and the weather API key, which the web UI is only told are set. A page
// loaded before they were hidden sends the placeholder back when it loses focus, so that's ignored.
void setSecret(StringConfigItem &item, const String &value) {
	if (validLogin(item, value) && value != item.value && value != passwordPlaceholder) {
		item = value;
		item.put();
		item.notify();	// Connects to the broker again, or fetches the weather, with it
	}

	broadcastUpdate("{\"type\":\"sv.update\",\"value\":{" + passwordJSON(item) + "}}");	// Also puts back anything refused
}

String randomAPPassword();

// Unlike the other passwords it's shown, on the Network page and on the displays, since it's there so
// that whoever can see the clock can join its access point. Clearing it makes a new random one. It's
// used the next time the access point starts.
void setAPPassword(const String &value) {
	String password = value.length() > 0 ? value : randomAPPassword();
	if (password.length() >= 8 && validLogin(apPassword, password) && password != apPassword.value) {
		apPassword = password;
		apPassword.put();
		xSemaphoreTake(wsMutex, portMAX_DELAY);	// Held while the Wi-Fi manager runs, see wifiManagerTaskFn()
		wifiManager->setAPCredentials(ssid.c_str(), apPassword.value.c_str());
		xSemaphoreGive(wsMutex);
	}

	broadcastToWebUI(apPassword);	// Also puts back anything refused
}

bool updateMdnsHostnameIfRunning(const char* newHostname, const char* instanceName = nullptr) {
    if (!newHostname || strlen(newHostname) == 0) {
        return false;
    }

    // Updates the hostname in place if mDNS is running.
    // Returns ESP_ERR_INVALID_STATE (and does NOT start mDNS) if it isn't running.
    if (mdns_hostname_set(newHostname) != ESP_OK) {
        return false;
    }

    if (instanceName != nullptr) {
        mdns_instance_name_set(instanceName);
    }

    return true;
}

// A name that works everywhere the hostname is used: DHCP, mDNS and the web UI's JSON. Letters, digits
// and hyphens, without a hyphen at either end.
bool validHostname(const String &name) {
	if (name.length() == 0 || name.length() > hostName.maxSize || name[0] == '-' || name[name.length() - 1] == '-') {
		return false;
	}

	for (int i = 0; i < name.length(); i++) {
		if (!isalnum((unsigned char)name[i]) && name[i] != '-') {
			return false;
		}
	}

	return true;
}

// A group of settings, like "web_login". Setting one does nothing, but would send what's in it to the
// web UI, passwords too.
bool isSettingsGroup(const BaseConfigItem *item) {
	if (item == &rootConfig) {
		return true;
	}

	for (int i = 0; configSetRoot[i] != 0; i++) {
		if (item == configSetRoot[i]) {
			return true;
		}
	}

	return false;
}

void updateValue(int screen, String pair) {
	if (screen != 8) {
		screenSaver->reset();
	}

	int index = pair.indexOf(':');
	DEBUG(pair)
	// _key has to hang around because key points to an internal data structure
	String _key = pair.substring(0, index);
	const char* key = _key.c_str();
	String value = pair.substring(index+1);
	BaseConfigItem *item = rootConfig.get(key);
	if (item == &webUser || item == &webPassword) {
		setWebLogin(*(StringConfigItem*)item, value);
	} else if (item == &MQTTBroker::getPassword() || item == &WeatherService::getWeatherToken()) {
		setSecret(*(StringConfigItem*)item, value);
	} else if (item == &apPassword) {
		setAPPassword(value);
	} else if (item == &redactPasswords) {
		redactPasswords = value == "true" ? true : false;
		redactPasswords.put();
		broadcastUpdate(redactPasswords);
	} else if (item == &hostName && !validHostname(value)) {
		broadcastToWebUI(hostName);	// Puts back what was refused
	} else if (item != 0 && !isSettingsGroup(item)) {
		item->fromString(value);
		item->put();
		// Order of below is important to maintain external consistency
		broadcastUpdate(*item);
		item->notify();
	} else if (_key == "get_weather") {
		setWeatherStatus(true, NULL);	// Straight away, the task waits a few seconds first
		uint32_t value = WEATHER_UPDATE;
		xQueueSend(weatherQueue, &value, 0);
	} else if (_key == "get_connection_log" || _key == "clear_connection_log") {
		if (_key == "clear_connection_log") {
			ConnectionLog::clear();
		}
		broadcastUpdate("{\"type\":\"sv.update\",\"value\":{\"connection_log\":\"" + ConnectionLog::toString() + "\"}}");
	} else if (_key == "wifi_ap") {
		setWiFiAP(value == "true" ? true : false);
	}
}

/*
 * Handle application protocol
 */
void handleWSMsg(AsyncWebSocketClient *client, char *data) {
	String wholeMsg(data);
	int code = wholeMsg.substring(0, wholeMsg.indexOf(':')).toInt();

	// 9 sets a value. The Backup page, 10, has no handler, see WSMenuHandler.cpp.
	if (code != 9) {
		if (code >= 0 && code < wsHandlers.length()) {
			if (wsHandlers[code] != NULL) {
				wsHandlers[code]->handle(client, data);
			}
		}
	} else {
		String message = wholeMsg.substring(wholeMsg.indexOf(':')+1);
		int screen = message.substring(0, message.indexOf(':')).toInt();
		String pair = message.substring(message.indexOf(':')+1);
		updateValue(screen, pair);
	}
}

void wsHandler(AsyncWebSocket *server, AsyncWebSocketClient *client, AwsEventType type, void *arg, uint8_t *data, size_t len) {
	//Handle WebSocket event
	switch (type) {
	case WS_EVT_CONNECT:
		DEBUG("WS connected")
		;
		// Anything queued while nobody was connected is out of date. Send it now, before the
		// client asks for the current state, rather than after.
		sendPendingUpdates();

		// Send updates queued by other tasks whenever async_tcp polls the client, see broadcastUpdate()
		client->client()->onPoll([](void *arg, AsyncClient *c) {
			sendPendingUpdates();
			((AsyncWebSocketClient*)arg)->_onPoll();	// What the web socket library registered
		}, client);
		break;
	case WS_EVT_DISCONNECT:
		DEBUG("WS disconnected")
		;
		break;
	case WS_EVT_ERROR:
		DEBUG("WS error")
		;
		DEBUG((char* )data)
		;
		break;
	case WS_EVT_PONG:
		DEBUG("WS pong")
		;
		break;
	case WS_EVT_DATA:	// Yay we got something!
		DEBUG("WS data")
		;
		AwsFrameInfo * info = (AwsFrameInfo*) arg;
		if (info->final && info->index == 0 && info->len == len) {
			//the whole message is in a single frame and we got all of it's data
			if (info->opcode == WS_TEXT) {
				DEBUG("WS text data");
				data[len] = 0;
				handleWSMsg(client, (char *) data);
			} else {
				DEBUG("WS binary data");
			}
		} else {
			DEBUG("WS data was split up!");
		}
		break;
	}
}

void mainHandler(AsyncWebServerRequest *request) {
	DEBUG("Got request")
	request->redirect("/app.html");	// Straight there, rather than through index.html and its refresh
}

void timeHandler(AsyncWebServerRequest *request) {
	DEBUG("Got time request")
	String wifiTime = request->getParam("time", true, false)->value();

	DEBUG(String("Setting time from wifi manager") + wifiTime);

	timeSync->setTime(wifiTime);
#ifndef NO_RTC
	rtcTimeSync->setTime(wifiTime);
#endif
	request->send(LittleFS, "/time.html");
}

/*
 * Called when <name>.tar.gz has been uploaded to, or deleted from, /ips/<dir> by
 * either the web UI or MQTT
 */
void filesChanged(const String &dir, const String &name, bool uploaded) {
	// If the file in use was replaced, unpack the new version
	if (uploaded) {
		if (dir == "faces" && name == IPSClock::getClockFace().value) {
			ipsClock->reloadClockFace();
		} else if (dir == "weather" && name == Weather::getIconPack().value) {
			weather->reloadIconPack();
		} else if (dir == "slides" && name == slidesSet->value) {
			reloadSlides = true;
		}
	} else if (dir == "faces") {
		IPSClock::forgetFaceColor(name);
	}

	wsFacesHandler.broadcast(*ws, 0);
	mqttBroker->sendFileDiscovery(dir);
}

#define DELETE_FACE_URL "/delete_face/"

void handleDelete(AsyncWebServerRequest *request) {
	DEBUG("Got delete request");

	String filename = request->url().substring(strlen(DELETE_FACE_URL));

	DEBUG(filename);

	// No '/' so it can't reach outside the current file set
	bool isNoSlides = fileSet->value == "slides" && filename == String(noSlides) + ".tar.gz";
	if (filename.length() > 0 && filename.endsWith(".tar.gz") && filename.indexOf('/') < 0 && !isNoSlides) {
		if (LittleFS.remove("/ips/" + fileSet->value + "/" + filename)) {
			fsChanged();
			request->send(200, "text/plain", "File deleted");

			filesChanged(fileSet->value, filename.substring(0, filename.lastIndexOf(".tar.gz")), false);
			return;
		}
	}

	request->send(500, "text/plain", "Delete failed");
}

// Outcome of a web upload, kept in request->_tempObject (which the request frees) until handleUploadDone() responds
struct UploadResult {
	int code;
	const char *message;
};

// Uploads are written here first so a failed upload doesn't destroy the file it was replacing
static const char *const webUploadTempFile = "/ips/web_upload.tmp";

// Called once the whole request has been received. Only respond here, a request can only have one response.
void handleUploadDone(AsyncWebServerRequest *request) {
	UploadResult *result = (UploadResult*)request->_tempObject;

	if (result == NULL) {
		request->send(400, "text/plain", "No file");
	} else {
		request->send(result->code, "text/plain", result->message);
	}
}

void handleUpload(AsyncWebServerRequest *request, String filename, size_t index, uint8_t *data, size_t len, bool final) {
	String name = filename.substring(0, filename.lastIndexOf(".tar.gz"));

	if (!index && request->_tempObject == NULL)
	{
		DEBUG((String) "UploadStart: " + filename);
		UploadResult *result = (UploadResult*)malloc(sizeof(UploadResult));
		if (result == NULL) {
			return;
		}
		*result = { 200, "File uploaded" };
		request->_tempObject = result;

		LittleFS.remove(webUploadTempFile);	// In case an earlier upload was cut short by a reset
		fsChanged();	// Also means the space check below uses an up to date figure

		if (!filename.endsWith(".tar.gz") || !ImageUnpacker::isValidName(name) || len < 2 || data[0] != 0x1f || data[1] != 0x8b) {
			*result = { 415, "Invalid file name or type" };
		} else if (request->contentLength() + 8192 > fsFreeBytes()) {
			*result = { 507, "Not enough space" };
		} else {
			// open the file on first call and store the file handle in the request object
			request->_tempFile = LittleFS.open(webUploadTempFile, "w");
			if (!request->_tempFile) {
				*result = { 500, "Could not create file" };
			}
		}
	}

	UploadResult *result = (UploadResult*)request->_tempObject;
	if (result == NULL || !request->_tempFile) {
		return;	// Failed already
	}

	if (len)
	{
		// stream the incoming chunk to the opened file
		DEBUG((String) "Writing: " + len + " byted");
		if (request->_tempFile.write(data, len) != len) {
			*result = { 500, "Write failed" };
			request->_tempFile.close();
			LittleFS.remove(webUploadTempFile);
			fsChanged();
			return;
		}
		fsChanged();	// Every chunk, in case the upload is abandoned part way through
	}
	if (final)
	{
		DEBUG((String) "UploadEnd: " + filename);
		// close the file handle as the upload is now done, and swap it in
		request->_tempFile.close();
		String path = "/ips/" + fileSet->value + "/" + filename;
		LittleFS.remove(path);
		bool renamed = LittleFS.rename(webUploadTempFile, path);
		fsChanged();
		if (renamed) {
			filesChanged(fileSet->value, name, true);
		} else {
			*result = { 500, "Could not save file" };
		}
	}
}

// Shows text instead of the time, like ~/set/custom over MQTT, e.g. curl -d value=12:34 http://<clock>/custom.
// Replies with the text being shown, so a GET just reads it.
void customHandler(AsyncWebServerRequest *request) {
	if (request->method() == HTTP_POST && request->hasArg("value")) {
		if (!IPSClock::setCustomData(request->arg("value"))) {
			request->send(400, "text/plain", "The value can be at most " + String(NUM_DIGITS) + " characters\n");
			return;
		}
		requestMqttPublish();
	}

	request->send(200, "text/plain", IPSClock::getCustomData().value + "\n");
}

static const char *const webLoginRealm = "IPS Clock";

// Never through the clock's own access point, which has a password of its own. That's how a forgotten
// login can be changed: the access point comes on when the clock can't join Wi-Fi at startup.
bool webLoginRequired(AsyncWebServerRequest *request) {
	return webUser.value.length() > 0 && webPassword.value.length() > 0 && !ON_AP_FILTER(request);
}

// Not every browser sends the login with the web socket's handshake, so the pages set this cookie
// and the web socket checks it instead. It changes when the login does.
String webLoginCookie() {
	String login = chipId + ":" + webUser.value + ":" + webPassword.value;
	uint8_t hash[32];
	mbedtls_sha256_ret((const unsigned char*)login.c_str(), login.length(), hash, 0);

	String cookie = "ips_login=";
	for (uint8_t b : hash) {
		cookie += "0123456789abcdef"[b >> 4];
		cookie += "0123456789abcdef"[b & 15];
	}

	return cookie;
}

void addWebLoginCookie(AsyncWebServerRequest *request, AsyncWebServerResponse *response) {
	if (webLoginRequired(request)) {
		response->addHeader("Set-Cookie", webLoginCookie() + "; Path=/; HttpOnly; SameSite=Strict");
	}
}

// Answers every request that needs the login and doesn't have it, before any other handler sees it
class WebLoginHandler : public AsyncWebHandler {
public:
	bool canHandle(AsyncWebServerRequest *request) override {
		if (!webLoginRequired(request)) {
			return false;
		}

		if (request->url() == ws->url()) {
			AsyncWebHeader *cookies = request->getHeader("Cookie");
			return cookies == NULL || ("; " + cookies->value() + ";").indexOf("; " + webLoginCookie() + ";") < 0;
		}

		return !request->authenticate(webUser.value.c_str(), webPassword.value.c_str(), webLoginRealm);
	}

	void handleRequest(AsyncWebServerRequest *request) override {
		request->requestAuthentication(webLoginRealm);	// Digest, so the browser doesn't send the password itself
	}
};

// The files in board_build.embed_files
#define SETTINGS_PAGE(name) \
	extern const uint8_t name##PageStart[] asm("_binary_data_" #name "_html_gz_start"); \
	extern const uint8_t name##PageEnd[] asm("_binary_data_" #name "_html_gz_end");

SETTINGS_PAGE(clock)
SETTINGS_PAGE(leds)
SETTINGS_PAGE(faces)
SETTINGS_PAGE(weather)
SETTINGS_PAGE(matrix)
SETTINGS_PAGE(mqtt)
SETTINGS_PAGE(network)
SETTINGS_PAGE(buttons)
SETTINGS_PAGE(backup)
SETTINGS_PAGE(info)

struct SettingsPage {
	const char *url;
	const uint8_t *start;
	const uint8_t *end;
};

// Served from the firmware rather than the filesystem, so they always match it, even when only the
// firmware was installed. The filesystem image has copies, for anything older that looks for them there.
static const SettingsPage settingsPages[] = {
	{ "/clock.html", clockPageStart, clockPageEnd },
	{ "/leds.html", ledsPageStart, ledsPageEnd },
	{ "/faces.html", facesPageStart, facesPageEnd },
	{ "/weather.html", weatherPageStart, weatherPageEnd },
	{ "/matrix.html", matrixPageStart, matrixPageEnd },
	{ "/mqtt.html", mqttPageStart, mqttPageEnd },
	{ "/network.html", networkPageStart, networkPageEnd },
	{ "/buttons.html", buttonsPageStart, buttonsPageEnd },
	{ "/backup.html", backupPageStart, backupPageEnd },
	{ "/info.html", infoPageStart, infoPageEnd }
};

#define EMBEDDED_FILE(name, file) \
	extern const uint8_t name##Start[] asm("_binary_data_" file "_gz_start"); \
	extern const uint8_t name##End[] asm("_binary_data_" file "_gz_end");

EMBEDDED_FILE(theme, "theme_css")
EMBEDDED_FILE(language, "language_js")
EMBEDDED_FILE(faviconSvg, "favicon_svg")
EMBEDDED_FILE(faviconPng, "favicon_png")
EMBEDDED_FILE(touchIcon, "apple_touch_icon_png")

struct EmbeddedFile {
	const char *url;
	const char *type;
	const uint8_t *start;
	const uint8_t *end;
};

// The web UI's look and its icons. The settings pages link the stylesheet as well as app.html, and theme.js
// swaps in the icon, so a clock with an older filesystem image, and so an older app.html, gets them too.
static const EmbeddedFile embeddedFiles[] = {
	{ "/theme.css", "text/css", themeStart, themeEnd },
	{ "/language.js", "application/javascript", languageStart, languageEnd },
	{ "/favicon.svg", "image/svg+xml", faviconSvgStart, faviconSvgEnd },
	{ "/favicon.png", "image/png", faviconPngStart, faviconPngEnd },
	{ "/apple-touch-icon.png", "image/png", touchIconStart, touchIconEnd }
};

// Browsers keep a page sent with an ETag and ask each time whether it has changed. When it hasn't, the
// clock answers with a few hundred bytes instead of the page. That matters most for app.html, 147 KB that
// was sent every time the web UI was opened, which left the clock short of memory while it did.

// For the files built into the firmware, which only change with it
static const String &firmwareEtag() {
	static String etag;

	if (etag.length() == 0) {
		char hex[17];
		const uint8_t *sha = esp_ota_get_app_description()->app_elf_sha256;
		snprintf(hex, sizeof(hex), "%02x%02x%02x%02x%02x%02x%02x%02x", sha[0], sha[1], sha[2], sha[3], sha[4], sha[5], sha[6], sha[7]);
		etag = String("\"") + hex + "\"";
	}

	return etag;
}

// For app.html, which only changes with a new filesystem image, so only after a restart. Empty if it's missing.
static const String &appEtag() {
	static String etag;

	if (etag.length() == 0) {
		// Whichever the server sends, see AsyncFileResponse
		fs::File file = LittleFS.exists("/app.html") ? LittleFS.open("/app.html") : LittleFS.open("/app.html.gz");
		if (file) {
			uint8_t buffer[512];
			uint32_t crc = 0;
			size_t n;
			while ((n = file.read(buffer, sizeof(buffer))) > 0) {
				crc = esp_rom_crc32_le(crc, buffer, n);
			}
			etag = "\"" + String(crc, HEX) + "-" + String(file.size()) + "\"";
		}
	}

	return etag;
}

// Sending app.html takes several KB for the few seconds it lasts. Several at once left Wi-Fi so little
// memory that it could stop sending for good. A browser only needs one, so more than two wait.
static uint8_t appSends = 0;	// Only used on async_tcp
static const uint8_t maxAppSends = 2;

// Where LittleFS is mounted, for calls that take a full path, like open()
static const char *const fsMountPoint = "/littlefs";

// app.html, read with open() and read(). Through a File, the C library gave each send a 4 KB buffer to read
// it through, on top of the web server's own. Closes the file once the browser has disconnected. Returns NULL
// if the file is missing.
static AsyncWebServerResponse *appResponse(AsyncWebServerRequest *request) {
	// Whichever the filesystem image has, as AsyncFileResponse did
	bool gzipped = !LittleFS.exists("/app.html");
	String path = String(fsMountPoint) + (gzipped ? "/app.html.gz" : "/app.html");
	struct stat info;
	if (stat(path.c_str(), &info) != 0 || info.st_size <= 0) {
		return NULL;
	}
	int fd = open(path.c_str(), O_RDONLY);
	if (fd < 0) {
		return NULL;
	}

	// Called in order, each time for the next part
	AsyncWebServerResponse *response = request->beginResponse("text/html", info.st_size, [fd](uint8_t *buffer, size_t maxLen, size_t index) -> size_t {
		ssize_t n = read(fd, buffer, maxLen);
		return n > 0 ? n : 0;
	});
	if (gzipped) {
		response->addHeader("Content-Encoding", "gzip");
	}

	appSends++;
	request->onDisconnect([fd]() {
		close(fd);
		appSends--;
	});

	return response;
}

// Answers the request if the browser's copy is current. Otherwise returns NULL.
AsyncWebServerResponse *notModified(AsyncWebServerRequest *request, const String &etag) {
	AsyncWebHeader *match = request->getHeader("If-None-Match");
	return etag.length() > 0 && match != NULL && match->value() == etag ? request->beginResponse(304) : NULL;
}

void addEtag(AsyncWebServerResponse *response, const String &etag) {
	if (etag.length() > 0) {
		response->addHeader("ETag", etag);
		response->addHeader("Cache-Control", "no-cache");	// Keep it, but check before using it
	}
}

// Sets or reads the number of LEDs, e.g. curl -d value=12 http://<clock>/led_count
// Replies with the current count, so a GET just reads it.
void ledCountHandler(AsyncWebServerRequest *request) {
	if (request->hasArg("value")) {
		int count = request->arg("value").toInt();
		if (count < 6 || count > 255) {
			request->send(400, "text/plain", "The value must be between 6 and 255\n");
			return;
		}
		ByteConfigItem &ledCount = Backlights::getLEDCount();
		if (ledCount.value != count) {
			ledCount = (byte)count;
			ledCount.put();
		}
	}

	request->send(200, "text/plain", String(Backlights::getLEDCount().value) + "\n");
}

void configureWebServer() {
	server->on("/led_count", HTTP_GET, ledCountHandler);

	// Before serveStatic(), which would find the copies in the filesystem
	for (const SettingsPage &page : settingsPages) {
		server->on(page.url, HTTP_GET, [&page](AsyncWebServerRequest *request) {
			AsyncWebServerResponse *response = notModified(request, firmwareEtag());
			if (response == NULL) {
				response = request->beginResponse_P(200, "text/html", page.start, page.end - page.start);
				response->addHeader("Content-Encoding", "gzip");
			}
			addEtag(response, firmwareEtag());
			addWebLoginCookie(request, response);	// So the web socket can reconnect after the login has changed
			request->send(response);
		});
	}

	for (const EmbeddedFile &file : embeddedFiles) {
		server->on(file.url, HTTP_GET, [&file](AsyncWebServerRequest *request) {
			AsyncWebServerResponse *response = notModified(request, firmwareEtag());
			if (response == NULL) {
				response = request->beginResponse_P(200, file.type, file.start, file.end - file.start);
				response->addHeader("Content-Encoding", "gzip");
			}
			addEtag(response, firmwareEtag());
			request->send(response);
		});
	}

	// The page that opens the web socket. It's in the filesystem, but served here to set the login cookie.
	server->on("/app.html", HTTP_GET, [](AsyncWebServerRequest *request) {
		AsyncWebServerResponse *response = notModified(request, appEtag());
		if (response == NULL) {
			if (appSends >= maxAppSends) {
				response = request->beginResponse(503);
				response->addHeader("Retry-After", "1");
				request->send(response);
				return;
			}
			response = appResponse(request);
			if (response == NULL) {
				request->send(404);	// The filesystem image is missing
				return;
			}
		}
		addEtag(response, appEtag());
		addWebLoginCookie(request, response);
		request->send(response);
	});

	SettingsBackup::begin(*server);	// Before serveStatic(), like the pages
	Language::begin(*server);

	server->serveStatic("/", LittleFS, "/");
	server->on("/", HTTP_GET, mainHandler).setFilter(ON_STA_FILTER);
	server->on("/custom", HTTP_GET | HTTP_POST, customHandler);
	server->on("/t", HTTP_POST, timeHandler).setFilter(ON_AP_FILTER);
	server->on("/upload_face", HTTP_POST, handleUploadDone, handleUpload);
	// A wildcard rather than a regex because std::regex adds well over 100K to the image
	server->on(DELETE_FACE_URL "*", HTTP_DELETE, handleDelete);
	server->serveStatic("/assets", LittleFS, "/assets");
	
#ifdef OTA
	otaUpdater.init(server, "/update", sendUpdateForm, sendUpdatingInfo);
#endif

	// attach AsyncWebSocket
	ws->onEvent(wsHandler);
	server->addHandler(ws);
	server->begin();
	ws->enable(true);
}


void setFace(const char *menuLabel) {
	if (IPSClock::getTimeOrDate() == IPSClock::WEATHER) {
		weather->getIconPack().fromString(menuLabel);
	} else if (IPSClock::getTimeOrDate() == IPSClock::SLIDE_SHOW) {
		slidesSet->fromString(menuLabel);
	} else {
		ipsClock->getClockFace().fromString(menuLabel);
	}
}

/*
Menu title background: 0x0A2D
Hilight background: 0x0926
Item background: 0x09A9
Disabled text: 0x74F7
text: 0xFFFF
*/
#define MENU_TEXT_TITLE 0xDF1C
#define MENU_TEXT_ITEM 0xA5B7
#define MENU_TEXT_HILIGHT 0xDF1C
#define MENU_TEXT_DISABLED 0x3B92
#define MENU_ITEM_BACKGROUND 0x00E5
#define MENU_TITLE_BACKGROUND 0x0a2d
#define MENU_ITEM_HILIGHT_BACKGROUND 0x0062
#define ITEM_BORDER_COLOR 0xFFFF
#define TITLE_BORDER_COLOR 0xFFFF

// The directory with the files for what's showing, and the one in use
String currentFiles(String &current) {
	switch (IPSClock::getTimeOrDate().value) {
		case IPSClock::WEATHER:
			current = Weather::getIconPack().value;
			return "/ips/weather";
		case IPSClock::SLIDE_SHOW:
			current = slidesSet->value;
			return "/ips/slides";
		default:
			current = IPSClock::getClockFace().value;
			return "/ips/faces";
	}
}

void initFacesMenu() {
	String postfix(".tar.gz");

	int display = IPSClock::getTimeOrDate();

	uint8_t font = TITLE_FONT;

	menu->reset();
	const char *displayTitle = "Clock Face";
	if (display == IPSClock::WEATHER)
		displayTitle = "Icons";
	else if (display == IPSClock::SLIDE_SHOW)
		displayTitle = "Slide Show";

	menu->setTitle(tr(displayTitle).c_str());
	eSPIMenu::Spec& itemSpec = menu->getItemSpec();
	itemSpec.setFont(TITLE_FONT);
	itemSpec.setItemColors(MENU_ITEM_BACKGROUND, MENU_TEXT_ITEM, MENU_ITEM_HILIGHT_BACKGROUND, MENU_TEXT_HILIGHT, MENU_ITEM_BACKGROUND, MENU_TEXT_DISABLED);
	itemSpec.setMargins(1, 1, 2, 2);
	itemSpec.setBorder(0, 2, 0, 0);
	itemSpec.setBorderColors(MENU_ITEM_BACKGROUND, ITEM_BORDER_COLOR, MENU_ITEM_BACKGROUND);

	eSPIMenu::Spec& titleSpec = menu->getTitleSpec();
	titleSpec.setFont(TITLE_FONT);
	titleSpec.setItemColors(MENU_TITLE_BACKGROUND, MENU_TEXT_TITLE, MENU_ITEM_HILIGHT_BACKGROUND, MENU_TEXT_HILIGHT, MENU_ITEM_BACKGROUND, MENU_TEXT_DISABLED);
	titleSpec.setMargins(2, 2, 2, 2);
	titleSpec.setBorder(0, 0, 1, 0);
	titleSpec.setBorderColors(TITLE_BORDER_COLOR, TITLE_BORDER_COLOR, TITLE_BORDER_COLOR);

	String current;
	String dirName = currentFiles(current);

	fs::File dir = LittleFS.open(dirName);
    String name = dir.getNextFileName();
	int optIndex = 0;
	bool selected = false;
    while(name.length() > 0 && optIndex < ESPI_MENU_MAX_ITEMS){
		String fileName = name.substring(dirName.length() + 1, name.length());
		String option = fileName.substring(0, fileName.lastIndexOf(postfix));
		if (display != IPSClock::SLIDE_SHOW || option != noSlides) {	// Added below, as it isn't really a file
			eSPIMenu::State state = option == current ? eSPIMenu::selected : eSPIMenu::none;
			menu->addItem(option.c_str(), state);
			optIndex++;
		}
        name = dir.getNextFileName();
	}
	if (display == IPSClock::SLIDE_SHOW && optIndex < ESPI_MENU_MAX_ITEMS) {
		menu->addItem(noSlides, eSPIMenu::none);
	}

	tfts->fillScreen(MENU_ITEM_BACKGROUND);
}

// After TLS has had the display buffer, see updateDisplays()
void redrawMenu() {
	tfts->getSprite().fillSprite(MENU_ITEM_BACKGROUND);
	menu->show();
	tfts->getSprite().pushSprite(0, 0);
}

// The display cycle is shown on the clock page, but stored apart from the other clock settings
String clockCallback() {
	return "\"display_cycle\":" + IPSClock::getDisplayCycle().toJSON() + "," + faceColorConfig.toJSON(true) + "," + slidesAvailableJSON();
}

// The MQTT page is sent everything but the password, and only whether there is one
String mqttCallback() {
	return passwordJSON(MQTTBroker::getPassword()) + "," + mqttBroker->statusJSON() + "," + homeAssistantConfig.toJSON(true) + "," + connectionConfig.toJSON(true);
}

// The same for the weather page's API key
String weatherCallback() {
	return passwordJSON(WeatherService::getWeatherToken()) + "," + weatherStatusJSON() + ",\"weather_text\":" + Weather::getWeatherText().toJSON();
}

String wifiCallback() {
	String wifiStatus = "\"wifi_ap\":";

	if ((WiFi.getMode() & WIFI_MODE_AP) != 0) {
		wifiStatus += "true";
	} else {
		wifiStatus += "false";
	}

	wifiStatus += ",";
	wifiStatus += diagnosticsConfig.toJSON(true);
	wifiStatus += ",\"hostname\":";
	wifiStatus += hostName.toJSON();	// Escaped, as one saved before names were checked could have anything in it
	wifiStatus += ",";
	wifiStatus += webLoginJSON();
	wifiStatus += ",";
	wifiStatus += passwordJSON(apPassword);
	wifiStatus += ",\"redact_passwords\":";
	wifiStatus += redactPasswords.toJSON();

	return wifiStatus;
}

String clockFacesCallback() {
	const String postfix(".tar.gz");
	const String quote("\"");
	const String quoteColonQuote("\":\"");
	const String comma_quote(",\"");

	String freeSpace = sizeText(fsFreeBytes());
	String options = "\"fs_free\":\"" + freeSpace + quote + comma_quote
#ifdef notdef
	 + "fs_size\":\"" + sizeText(fsTotalBytes()) + quote + comma_quote
#endif
	 ;
	options += "face_files\":{";
	String sep = quote;
	String dirName = "/ips/" + fileSet->value;
	fs::File dir = LittleFS.open(dirName);
    String name = dir.getNextFileName();
    while(name.length() > 0){
		String fileName = name.substring(dirName.length() + 1, name.length());
		String option = fileName.substring(0, fileName.lastIndexOf(postfix));
		if (fileSet->value == "slides" && option == noSlides) {	// Added below, as it isn't really a file
			name = dir.getNextFileName();
			continue;
		}
		options += sep;
		options += option;
		options += quoteColonQuote;
		options += fileName;
		options += quote;
		sep = comma_quote;
        name = dir.getNextFileName();
    }
	dir.close();

	if (fileSet->value == "slides") {
		options += sep + noSlides + quoteColonQuote + noSlides + postfix + quote;
	}

	options += "}";

	return options;
}

void ledTaskFn(void *pArg) {
	backlights = new Backlights();
	backlights->begin();

	while (true) {
		uint8_t count = Backlights::getLEDCount().value;
		if (backlights->getLEDCount() != count) {
			backlights->begin();
		}

		if (ipsClock != NULL) {
			backlights->setOn(ipsClock->ledsOn());
			backlights->setBrightness(ipsClock->getLEDBrightness());
			backlights->loop();
		}
		delay(16);
	}
}

void setWiFiCredentials(const char *ssid, const char *password)
{
	WiFi.disconnect();
	wifiManager->setRouterCredentials(ssid, password);
	wifiManager->connect();
}

class EleksTubeImprovWiFiDevice : public ImprovWiFiDevice {
public:
	EleksTubeImprovWiFiDevice(const char *deviceName, const char *deviceType, const char *deviceId, const char *deviceSecret)
		: ImprovWiFiDevice(deviceName, deviceType, deviceId, deviceSecret) {}
protected:
    void connectWiFi(const char *ssid, const char *password) override {
        setWiFiCredentials(ssid, password);
    }

    bool getHostName(String &hostName) override {
        hostName = ::hostName.value;
        return true;
    }

    /**
     * Override the setHostName method to save the device's hostname to preferences.
     * This method is called when the device receives a SET_HOSTNAME command from the Improv protocol.
     */
    improv::Error setHostName(const char *hostName) override {
		::hostName = hostName;
		::hostName.put();
		::hostName.notify();

        return improv::Error::ERROR_NONE;
    }
};

void improvTaskFn(void *pArg) {
	EleksTubeImprovWiFiDevice improvWiFi(
        manifest[0],
        manifest[1],
        manifest[2],
        manifest[3]
	);

	DEBUG("Running improv");

	while (true) {
		xSemaphoreTake(wsMutex, portMAX_DELAY);
		improvWiFi.loop();
		xSemaphoreGive(wsMutex);
		
		delay(10);
	}
}

void commitEEPROMTaskFn(void *pArg) {
	while(true) {
		for (uint8_t i = 0; i < 60; i++) {
			delay(1000);
			ConnectionLog::save();	// Soon, as someone may unplug a clock that has lost its connection
		}
//		DEBUG("Committing config");
		config.commit();
	}
}

// config.init() resets every setting to its default if the set of settings has changed, which it
// recognises by a checksum of their names. Settings added since then are stored after the others,
// so if EEPROM holds an earlier set, keep it and just add the new settings.
// config.init() resets every setting to its default if the set of settings has changed, which it
// recognises by a checksum of their names. Settings added since then are stored after the others,
// so if EEPROM holds an earlier set, keep it and just add the new settings.
// config.init() resets every setting to its default if the set of settings has changed, which it
// recognises by a checksum of their names. Settings added since then are stored after the others,
// so if EEPROM holds an earlier set, keep it and just add the new settings.
void upgradeEEPROM() {
	unsigned int storedChecksum = 0;
	EEPROM.get(0, storedChecksum);

	// Already up to date (or blank EEPROM, which config.init() handles)
	if (storedChecksum == rootConfig.getChecksum(0)) {
		return;
	}

	// Start with "root"'s own base checksum (index = 0)
	unsigned int runningChecksum = rootConfig.BaseConfigItem::getChecksum(0);
	bool matched = false;

	for (int i = 0; rootConfig.value[i] != 0; i++) {
		if (matched) {
			// Already matched the older version in EEPROM; write defaults for all newer items
			rootConfig.value[i]->put();
			continue;
		}

		// Accumulate this item's checksum just like CompositeConfigItem::getChecksum(0) does
		runningChecksum += rootConfig.value[i]->getChecksum(i) ^ 0;

		if (runningChecksum == storedChecksum) {
			matched = true;
		}
	}

	if (matched) {
		EEPROM.put(0, rootConfig.getChecksum(0));
		config.commit();
	}
}

// From letters and digits that can't be mistaken for each other, so it's easy to copy off the displays
String randomAPPassword() {
	// None that look alike, and none as wide as m and w, so that 8 always fit on a line of the
	// displays in the bigger text. The fewest WPA2 allows, but it's only on while setting up.
	const char *characters = "abcdefghijknpqrstuvxyz23456789";	// 30
	String password;

	// esp_random() is only really random while Wi-Fi is on, or with the bootloader's source, which
	// mustn't be used while Wi-Fi is on
	bool wifiOff = WiFi.getMode() == WIFI_OFF;
	if (wifiOff) {
		bootloader_random_enable();
	}
	for (int i = 0; i < 8; i++) {
		password += characters[esp_random() % 30];
	}
	if (wifiOff) {
		bootloader_random_disable();
	}

	return password;
}

void simulateOldEEPROM() {
    // Build the 2.1.13 config set (everything except passwordConfig)
    IRAMPtrArray<BaseConfigItem*> set2113 {
        &globalConfig, &clockConfig, &ledConfig, &facesConfig,
        &weatherConfig, &matrixConfig, &mqttConfig, &networkConfig,
        &cycleConfig, &webLoginConfig, &accessPointConfig, 0
    };
    CompositeConfigItem config2113("root", 0, set2113);

    // Overwrite the stored checksum with the 2.1.13 checksum
    EEPROM.put(0, config2113.getChecksum(0));
    config.commit();
}

void initFromEEPROM() {
//	config.setDebugPrint(debugPrint);
	upgradeEEPROM();
	config.init();
//	rootConfig.debug(debugPrint);
	rootConfig.get();	// Read all of the config values from EEPROM

#ifdef FIXED_AP_PASSWORD
	apPassword = "secretsauce";
	apPassword.put();
	config.commit();
#else
	if (apPassword.value.length() < 8) {	// The first start, or the first since upgrading
		apPassword = randomAPPassword();
		apPassword.put();
		config.commit();
	}
#endif

	// The browser's check is for the message. SetupServer() checks again.
	hostnameParam = new AsyncWiFiManagerParameter("Hostname", "Hostname", hostName.value.c_str(), 63,
		"required pattern='[A-Za-z0-9]([A-Za-z0-9\\-]*[A-Za-z0-9])?' title='Letters, digits and hyphens, without a hyphen at either end'");
}

void connectedHandler() {
	tfts->setStatus(WiFi.localIP().toString());
	DEBUG("connectedHandler");
	MDNS.end();
	MDNS.begin(hostName.value.c_str());
	MDNS.addService("http", "tcp", 80);

	if (!wifiManager->isAP()) {
		uint32_t value = WEATHER_UPDATE;
		xQueueSend(weatherQueue, &value, 0);	// May not work if AP is active
	}
}

void apChange(AsyncWiFiManager *wifiManager) {
	DEBUG("apChange()");
	DEBUG(wifiManager->isAP());
	if (wifiManager->isAP()) {
		tfts->setStatus(ssid);
	} else {
		tfts->setStatus(tr("AP Destroyed..."));
		uint32_t value = WEATHER_UPDATE;
		xQueueSend(weatherQueue, &value, 0);	// Not enough memory to make an HTTPS request while AP is active
	}

	// So the Network page's switch doesn't go on saying otherwise when the access point closes by itself
	broadcastUpdate(String("{\"type\":\"sv.update\",\"value\":{\"wifi_ap\":") + (wifiManager->isAP() ? "true" : "false") + "}}");
}

// An access point that's forgotten about keeps the weather from updating and its name and password on
// the displays, so it closes when nobody has been on it for a while. Not if the clock isn't on a
// network, when the access point is the only way to reach it.
void closeIdleAccessPoint() {
	static const unsigned long CHECK_MS = 5000;
	static const unsigned long IDLE_MS = 10 * 60 * 1000;
	static unsigned long lastChecked = 0;
	static unsigned long lastInUse = 0;

	if (!wifiManager->isAP() || !WiFi.isConnected()) {
		lastInUse = millis();
		return;
	}

	if (millis() - lastChecked < CHECK_MS) {
		return;
	}
	lastChecked = millis();

	if (WiFi.softAPgetStationNum() > 0) {
		lastInUse = millis();
	} else if (millis() - lastInUse >= IDLE_MS) {
		lastInUse = millis();
		wifiManager->stopConfigPortal();
	}
}

void setWiFiAP(bool on) {
	if (on) {
		wifiManager->startConfigPortal(ssid.c_str(), apPassword.value.c_str());
	} else {
		wifiManager->stopConfigPortal();
	}
}

// Saves an address from the portal's form in its canonical form, or empty if it isn't one
void setAddress(StringConfigItem &item, const String &value) {
	IPAddress address;
	String newValue = address.fromString(value) && (uint32_t)address != 0 ? address.toString() : "";
	if (newValue != item.value) {
		item = newValue;
		staticAddressChanged = true;
	}
}

// The Wi-Fi portal keeps the static address it is given to itself, and forgets it when the clock
// restarts. This sees the portal's form before the portal does, so SetupServer() can save it with
// the other settings.
void captureStaticAddress(AsyncWebServerRequest *request) {
	// Only the Configure Static WiFi page has the address fields
	if (request->hasArg("ip")) {
		setAddress(staticIP, request->arg("ip"));
		setAddress(staticGateway, request->arg("gw"));
		setAddress(staticSubnet, request->arg("sn"));
		setAddress(staticDNS1, request->arg("dns1"));
		setAddress(staticDNS2, request->arg("dns2"));
	}
}

// Gives the Wi-Fi portal the saved static address, if there is one. The portal uses it to connect
// and shows it on the Configure Static WiFi page.
void setStaticAddress() {
	wifiManager->setSaveFormCallback(captureStaticAddress);

	IPAddress ip, gateway, subnet, dns1, dns2;
	if (ip.fromString(staticIP.value)) {
		gateway.fromString(staticGateway.value);
		if (!subnet.fromString(staticSubnet.value)) {
			subnet = IPAddress(255, 255, 255, 0);
		}
		if (!dns1.fromString(staticDNS1.value)) {
			dns1 = gateway;	// Routers usually answer DNS queries, and the clock needs DNS for NTP and the weather
		}
		dns2.fromString(staticDNS2.value);
		wifiManager->setSTAStaticIPConfig(ip, gateway, subnet, dns1, dns2);
	}
}

void SetupServer() {
	DEBUG("SetupServer()");
	String name(hostnameParam->getValue());
	if (validHostname(name)) {
		hostName = name;
		hostName.put();
	}
	if (staticAddressChanged) {
		// The portal has already reconnected with the old address, and it can't go back to DHCP.
		// Restart so the new address is used.
		networkConfig.put();
		config.commit();
		delay(500);	// Let the reply to the form go
		ESP.restart();
	}
	config.commit();
	createSSID();
	wifiManager->setAPCredentials(ssid.c_str(), apPassword.value.c_str());
	DEBUG(hostName.value.c_str());
	MDNS.begin(hostName.value.c_str());
	MDNS.addService("http", "tcp", 80);
//	getTime();
}

void wifiManagerTaskFn(void *pArg) {
	while(true) {
		xSemaphoreTake(wsMutex, portMAX_DELAY);
		wifiManager->loop();
		xSemaphoreGive(wsMutex);

		closeIdleAccessPoint();
		WiFiWatchdog::loop();
		ConnectionLog::loop();

		delay(50);
	}
}

void setup() {
	/*
	* setup() runs on core 1
	*/
	if (psramFound()) {
		// So we don't run out of heap on s2 boards
		heap_caps_malloc_extmem_enable(512);
	}

	Serial.begin(115200);
	Serial.setDebugOutput(false);
	TLSArena::init();	// Before the weather task can use TLS

	DEBUG("Setup...");

	wsMutex = xSemaphoreCreateMutex();
	memMutex = xSemaphoreCreateMutex();
	fsSpaceMutex = xSemaphoreCreateMutex();
    weatherQueue = xQueueCreate(5, sizeof(uint32_t));
    wsPendingQueue = xQueueCreate(8, sizeof(String*));

	tfts = new TFTs();

	// Has to be early in the initialization so improv gets a quick response after the install.
	xTaskCreatePinnedToCore(
		improvTaskFn, /* Function to implement the task */
		"Improv task", /* Name of the task */
		4096,  /* Stack size in bytes. Answering the web installer needed about 2.2K, more than 2K */
		NULL,  /* Task input parameter */
		tskIDLE_PRIORITY + 3,  /* So improv is snappy */
		&improvTask,  /* Task handle. */
		0
	);

	LittleFS.begin(false, fsMountPoint);
	Language::load();

	// Setup TFTs
	tfts->begin(LittleFS);
	tfts->fillScreen(TFT_BLACK);
	tfts->setTextColor(TFT_WHITE, TFT_BLACK);
	tfts->setCursor(0, 0, 2);
	tfts->setStatus("setup...");

	menu = new eSPIMenu::Menu(&tfts->getSprite());

	// MQTT topics and Home Assistant's unique IDs are made from this. Use the default
	// hostname rather than the clock's own so it stays the same so entities keep their IDs.
	mqttId = (chipId + hostName).substring(0, 31);

	EEPROM.begin(2048);
	initFromEEPROM();
	createSSID();

	hostName.setCallback(onHostnameChanged);

	timeSync = new EspSNTPTimeSync(IPSClock::getTimeZone().value, asyncTimeSetCallback, asyncTimeErrorCallback);
	timeSync->init();
	makeRoomForTimeZone();
	useTimeServer(NULL);	// Before the network is up, like init() itself
	timeServer.setCallback(onTimeServerChanged);

#if defined(DS1302)
	rtcTimeSync = new EspDS1302TimeSync(DS1302_IO, DS1302_SCLK, DS1302_CE);
#elif defined(RX8025T)
	rtcTimeSync = new EspRX8025TTimeSync(RX8025T_SDA_PIN, RX8025T_SCL_PIN);
#elif !defined(NO_RTC)
	rtcTimeSync = new EspRTCTimeSync(RTC_SDA_PIN, RTC_SCL_PIN);
#endif

#ifndef NO_RTC
	rtcTimeSync->init();
	rtcTimeSync->enabled(true);
#endif

	mqttBroker = new MQTTBroker();
	MQTTBroker::getHost().setCallback(onMqttParamsChanged);
	MQTTBroker::getPort().setCallback(onMqttParamsChanged);
	MQTTBroker::getUser().setCallback(onMqttParamsChanged);
	MQTTBroker::getPassword().setCallback(onMqttParamsChanged);
	for (int i = 0; i < MQTTBroker::NUM_ENTITY_GROUPS; i++) {
		MQTTBroker::getEntityGroups()[i].setCallback([](ConfigItem<boolean> &) { requestMqttDiscovery(); });
	}
	MQTTBroker::getConnectionTimeout().setCallback([](ConfigItem<int> &item) {
		if (item.value < 30 || item.value > 3600) {	// Cleared on the web page, for example
			item.value = 120;
			item.put();
			broadcastToWebUI(item);
		}
		requestMqttDiscovery();
	});

	IPSClock::getTimeZone().setCallback(onTimezoneChanged);

    xTaskCreatePinnedToCore(
          commitEEPROMTaskFn, /* Function to implement the task */
          "Commit EEPROM task", /* Name of the task */
		  3072,  /* Stack size in bytes. Writing the settings to flash used over 1.5K of 2K */
          NULL,  /* Task input parameter */
		  tskIDLE_PRIORITY,  /* More than background tasks */
          &commitEEPROMTask,  /* Task handle. */
		  xPortGetCoreID()
		  );

    xTaskCreatePinnedToCore(
		ledTaskFn, /* Function to implement the task */
		"led task", /* Name of the task */
		1500,  /* Stack size in words */
		NULL,  /* Task input parameter */
		tskIDLE_PRIORITY + 2,  /* Priority of the task (idle) */
		&ledTask,  /* Task handle. */
		1	/*  */
	);

	// Not on core 0 with Wi-Fi and lwIP, which take it from this task whenever they need it. Drawing and
	// unpacking images can keep this task busy for many seconds, and when that also kept core 0's idle
	// task from running for 5 seconds, the task watchdog restarted the clock.
	xTaskCreatePinnedToCore(
		clockTaskFn, /* Function to implement the task */
		"Clock task", /* Name of the task */
		5000,  /* Stack size in words */
		NULL,  /* Task input parameter */
		tskIDLE_PRIORITY + 1,  /* More than background tasks */
		&clockTask,  /* Task handle. */
		1
	);

	tfts->setStatus(tr("Connecting..."));

	wifiManager->setDebugOutput(false);
	wifiManager->setHostname(hostName.value.c_str());	// name router associates DNS entry with
	wifiManager->setCustomOptionsHTML("<br><form action='/t' name='time_form' method='post'><button name='time' onClick=\"{var now=new Date();this.value=now.getFullYear()+','+(now.getMonth()+1)+','+now.getDate()+','+now.getHours()+','+now.getMinutes()+','+now.getSeconds();} return true;\">Set Clock Time</button></form><br><form action=\"/app.html\" method=\"get\"><button>Configure Clock</button></form>");
	wifiManager->addParameter(hostnameParam);
	wifiManager->setSaveConfigCallback(SetupServer);
	wifiManager->setConnectedCallback(connectedHandler);
	wifiManager->setAPCallback(apChange);
	wifiManager->setAPCredentials(ssid.c_str(), apPassword.value.c_str());
	server->addHandler(new WebLoginHandler());	// Before any other handler, so it sees every request first
	setStaticAddress();

	// After a cold boot some clocks transmit far more weakly than the power they report, so the
	// router can barely hear them and connecting fails. Setting the power again fixes it. Seen on an
	// ESP32-PICO-D4, see https://github.com/judge2005/EleksTubeIPS/issues/93. Not WiFi.setTxPower(),
	// which does nothing until Wi-Fi's start event has been handled.
	ConnectionLog::setEnabled(logConnections);
	logConnections.setCallback([](ConfigItem<boolean> &item) { ConnectionLog::setEnabled(item); });
	ConnectionLog::begin();
	WiFi.mode(WIFI_STA);
	esp_wifi_set_max_tx_power(WIFI_POWER_19_5dBm);
	// When this runs out, opening the access point cancels the connection and starts it again, so allow
	// for a slow router. A clock with no network saved doesn't wait.
	wifiManager->setConnectTimeout(10000);	// milliseconds
	wifiManager->start();
	wifiManager->setConnectTimeout(5000);	// Later ones hold up the Wi-Fi manager's task, and the web UI with it
	esp_wifi_set_max_tx_power(WIFI_POWER_19_5dBm);

	configureWebServer();

	/*
	 * Very occasionally the wifi stack will close with a beacon timeout error.
	 *
	 * This is apparently related to it not being able to allocate a buffer at
	 * some point because of a transitory memory issue.
	 *
	 * In older versions this issue is not well handled so the wifi stack never
	 * recovers. The work-around is to not allow the wifi radio to sleep.
	 *
	 * https://github.com/espressif/esp-idf/issues/11615
	 */
	esp_wifi_set_ps(WIFI_PS_NONE);

	xTaskCreatePinnedToCore(
		wifiManagerTaskFn,    /* Function to implement the task */
		"WiFi Manager task",  /* Name of the task */
		3000,                 /* Stack size in words */
		NULL,                 /* Task input parameter */
		tskIDLE_PRIORITY + 2, /* Priority of the task (idle) */
		&wifiManagerTask,     /* Task handle. */
		0
	);

    xTaskCreatePinnedToCore(
		weatherTaskFn, /* Function to implement the task */
		"Weather client task", /* Name of the task */
		6144,  /* Stack size in words */
		NULL,  /* Task input parameter */
		tskIDLE_PRIORITY,  /* More than background tasks */
		&weatherTask,  /* Task handle. */
		xPortGetCoreID()
	);

    DEBUG("setup() running on core ");
    DEBUG(xPortGetCoreID());

	DEBUG(getCpuFrequencyMhz());

    vTaskDelete(NULL);	// Delete this task (so loop() won't be called)
}

void loop() {
	
}
