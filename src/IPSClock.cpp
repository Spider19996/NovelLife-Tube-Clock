#include "TFTs.h"
#include "IPSClock.h"
#include "ColorConversion.h"
#include <nvs.h>

extern void broadcastUpdate(const BaseConfigItem& item);
extern void broadcastFSChange();
extern void requestMqttPublish();

static const char *const digitToName[] = { "0", "1", "2", "3", "4", "5", "6", "7", "8", "9" };

// Shows a number of two digits. The digit for the tens is the one after the digit for the ones.
static void showNumber(uint8_t onesDigit, uint8_t number, bool leadingZero = true) {
    tfts->setDigit(onesDigit, digitToName[number % 10]);
    tfts->setDigit(onesDigit + 1, number < 10 && !leadingZero ? "space" : digitToName[number / 10]);
}

// The image for a character of the user's own text, see setCustomData()
static const char *customImage(char c) {
    switch (c) {
        case ':': return "colon";
        case 'a': return "am";
        case 'p': return "pm";
        default: return c >= '0' && c <= '9' ? digitToName[c - '0'] : "space";
    }
}

// The color last used with each clock face, in flash of its own as there can be any number of faces. This bit
// next to the tint is set for a face whose image isn't behind the weather.
static const char *const faceColorsName = "face_colors";
static const uint32_t NO_WEATHER_BACKGROUND = 0x80;

static uint32_t currentFaceColor() {
    return IPSClock::getFaceTint().value | IPSClock::getFaceHue().value << 8
        | (IPSClock::getWeatherBackground().value ? 0 : NO_WEATHER_BACKGROUND)
        | IPSClock::getFaceSaturation().value << 16 | (uint32_t)IPSClock::getFaceValue().value << 24;
}

// A key is at most 15 characters and a face's name can be longer, so it's a hash of the name (FNV-1a)
static void faceColorKey(const String &face, char (&key)[9]) {
    uint32_t hash = 2166136261u;
    for (size_t i = 0; i < face.length(); i++) {
        hash = (hash ^ (uint8_t)face[i]) * 16777619u;
    }
    snprintf(key, sizeof(key), "%08x", (unsigned int)hash);
}

static void saveFaceColor(const String &face, uint32_t color) {
    nvs_handle_t nvs;
    if (nvs_open(faceColorsName, NVS_READWRITE, &nvs) == ESP_OK) {
        char key[9];
        faceColorKey(face, key);
        uint32_t saved;
        if (nvs_get_u32(nvs, key, &saved) != ESP_OK || saved != color) {
            nvs_set_u32(nvs, key, color);
            nvs_commit(nvs);
        }
        nvs_close(nvs);
    }
}

static void setFaceColorItem(ByteConfigItem &item, uint8_t value) {
    if (item.value != value) {
        item = value;
        item.put();
        broadcastUpdate(item);
    }
}

// Leaves color as it is if the face doesn't have one
static void readFaceColor(const String &face, uint32_t &color) {
    nvs_handle_t nvs;
    if (nvs_open(faceColorsName, NVS_READONLY, &nvs) == ESP_OK) {
        char key[9];
        faceColorKey(face, key);
        nvs_get_u32(nvs, key, &color);
        nvs_close(nvs);
    }
}

static void loadWeatherBackground(const String &face) {
    uint32_t color = 0;
    readFaceColor(face, color);
    IPSClock::getWeatherBackground() = (color & NO_WEATHER_BACKGROUND) == 0;
}

// A face without one is shown as it is
static void loadFaceColor(const String &face) {
    uint32_t color = currentFaceColor() & ~0xffu;
    readFaceColor(face, color);

    setFaceColorItem(IPSClock::getFaceHue(), color >> 8);
    setFaceColorItem(IPSClock::getFaceSaturation(), color >> 16);
    setFaceColorItem(IPSClock::getFaceValue(), color >> 24);
    setFaceColorItem(IPSClock::getFaceTint(), color & ~NO_WEATHER_BACKGROUND);
    requestMqttPublish();
}

void IPSClock::forgetFaceColor(const String &face) {
    nvs_handle_t nvs;
    if (nvs_open(faceColorsName, NVS_READWRITE, &nvs) == ESP_OK) {
        char key[9];
        faceColorKey(face, key);
        nvs_erase_key(nvs, key);
        nvs_commit(nvs);
        nvs_close(nvs);
    }
}

IPSClock::IPSClock() {
}

// One character per display: a digit, ':', 'a' for AM, 'p' for PM, or ' ' or '_' for a space. Anything
// else shows as a space. Empty, "clear" or "CLEAR" goes back to the time. Returns false if it is too long.
bool IPSClock::setCustomData(const String &value) {
    if (value.length() > NUM_DIGITS) {
        return false;
    }

    getCustomData() = (value == "clear" || value == "CLEAR") ? String() : value;
    return true;
}

void IPSClock::init() {
	displayTimer.init(millis(), 0);
    oldClockFace = getClockFace().value;
    loadWeatherBackground(oldClockFace);
    seenFaceColor = currentFaceColor();
}

void IPSClock::checkIconPack() {
    uint32_t color = currentFaceColor();
    if (color != seenFaceColor) {
        seenFaceColor = color;
        faceColorChanged = millis();
        faceColorUnsaved = true;
    }
    unsigned long sinceColor = millis() - faceColorChanged;

    if (reloadFace || getClockFace().value != oldClockFace) {
        // Home Assistant can set the color and then the face, in which case it's the new face's color
        bool colorIsForNewFace = faceColorUnsaved && sinceColor < 1000;
        if (!colorIsForNewFace) {
            saveFaceColor(oldClockFace, color);
        }

        reloadFace = false;
        getClockFace() = imageUnpacker->unpackImages("/ips/faces/", "/ips/cache", getClockFace(), oldClockFace);
        getClockFace().put();
        broadcastUpdate(getClockFace());
        broadcastFSChange();
        // It's still the old face if the new one couldn't be unpacked. The color can be set while it's unpacked.
        if (getClockFace().value != oldClockFace) {
            bool colorIsForOldFace = !colorIsForNewFace && currentFaceColor() == color;
            loadWeatherBackground(getClockFace());
            broadcastUpdate(getWeatherBackground());
            if (colorIsForOldFace) {
                loadFaceColor(getClockFace());
                seenFaceColor = currentFaceColor();
                faceColorUnsaved = false;
            }
        }
        oldClockFace = getClockFace();
        tfts->claim();
        tfts->invalidateAllDigits();
        tfts->release();
    } else if (faceColorUnsaved && sinceColor > 3000) {     // Not all the ones a slider goes through
        faceColorUnsaved = false;
        saveFaceColor(oldClockFace, color);
    }
}

// Colors the digits that are drawn until stopTint(). The rainbow moves on every minute, so that no display
// keeps its color, and all of them are only drawn again that often.
static void startFaceTint(const struct tm &now) {
    byte mode = IPSClock::getFaceTint();
    if (mode == IPSClock::ORIGINAL) {
        tfts->startTint(0);
        return;
    }
    if (mode == IPSClock::RANDOM) {
        tfts->startRandomTint();
        return;
    }

    uint16_t colors[NUM_DIGITS];
    for (uint8_t digit = 0; digit < NUM_DIGITS; digit++) {
        if (mode == IPSClock::RAINBOW) {
            uint8_t hue = digit * 256 / NUM_DIGITS + (now.tm_hour * 60 + now.tm_min) * 16;
            colors[digit] = hsv2rgb565(hue, 255, 255);
        } else {
            colors[digit] = hsv2rgb565(IPSClock::getFaceHue(), IPSClock::getFaceSaturation(), IPSClock::getFaceValue());
        }
    }
    tfts->startTint(colors);
}

void IPSClock::loop() {
    unsigned long nowMs = millis();

    // display refresh
    if (displayTimer.expired(nowMs)) {
        struct tm now;
        suseconds_t uSec;
        pTimeSync->getLocalTime(&now, &uSec);
        suseconds_t realms = uSec / 1000;
        if (realms > 1000) {
            realms = realms % 1000;	// Something went wrong so pick a safe number for 1000 - realms...
        }
        unsigned long tDelay = 1000 - realms;

        tfts->claim();
        tfts->setDimming(getBrightnessConfig());
        tfts->setImageRows(TFT_HEIGHT);
        tfts->checkStatus();
        tfts->enableAllDisplays();

        startFaceTint(now);
        const String &customData = getCustomData().value;
        if (customData.length() > 0) {
            for (uint8_t i = 0; i < NUM_DIGITS; i++) {  // From the left, which is the highest digit
                tfts->setDigit(HOURS_TENS - i, customImage(i < customData.length() ? customData[i] : ' '));
            }
        } else if (getTimeOrDate().value == TIME) {
            if (getFourDigitDisplay() == SIX) {
                showNumber(SECONDS_ONES, now.tm_sec);
                showNumber(MINUTES_ONES, now.tm_min);
            } else {
                showNumber(SECONDS_TENS, now.tm_min);
                tfts->setDigit(MINUTES_TENS, now.tm_sec % 2 == 0 ? "space" : "colon");
            }

            uint8_t hour = now.tm_hour;
            if (getHourFormat()) {  // true = 12 hour display
                hour = hour % 12 == 0 ? 12 : hour % 12;
            }
            showNumber(HOURS_ONES, hour, getLeadingZero());
        } else {    // The date, DD.MM.YY
            showNumber(SECONDS_ONES, now.tm_year);
            showNumber(MINUTES_ONES, now.tm_mon);
            showNumber(HOURS_ONES, now.tm_mday);
        }
        tfts->stopTint();
        tfts->release();

        displayTimer.init(nowMs, tDelay);
    }
}
