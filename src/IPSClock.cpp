#include "TFTs.h"
#include "IPSClock.h"
#include "ColorConversion.h"
#include <nvs.h>

extern void broadcastUpdate(const BaseConfigItem& item);
extern void broadcastFSChange();
extern void requestMqttPublish();

IRAMPtrArray<const char*> IPSClock::digitToName {
    "0",
    "1",
    "2",
    "3",
    "4",
    "5",
    "6",
    "7",
    "8",
    "9"
};

// The color last used with each clock face, in flash of its own as there can be any number of faces
static const char *const faceColorsName = "face_colors";

static uint32_t currentFaceColor() {
    return IPSClock::getFaceTint().value | IPSClock::getFaceHue().value << 8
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

// A face without one is shown as it is
static void loadFaceColor(const String &face) {
    uint32_t color = currentFaceColor() & ~0xffu;
    nvs_handle_t nvs;
    if (nvs_open(faceColorsName, NVS_READONLY, &nvs) == ESP_OK) {
        char key[9];
        faceColorKey(face, key);
        nvs_get_u32(nvs, key, &color);
        nvs_close(nvs);
    }

    setFaceColorItem(IPSClock::getFaceHue(), color >> 8);
    setFaceColorItem(IPSClock::getFaceSaturation(), color >> 16);
    setFaceColorItem(IPSClock::getFaceValue(), color >> 24);
    setFaceColorItem(IPSClock::getFaceTint(), color);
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
    seenFaceColor = currentFaceColor();
}

/*
 * Works out whether the display schedule says the clock should be on. Getting the local time
 * is relatively slow and clockOn() is called a lot, including by the LED task which has very
 * little stack. So the clock task calls this and it only does the work once a second.
 */
void IPSClock::updateSchedule() {
    unsigned long nowMs = millis();

    if (!scheduleTimer.expired(nowMs)) {
        return;
    }
    scheduleTimer.init(nowMs, 1000);

	struct tm now;
	suseconds_t uSec;
    bool on = false;

	if (getDisplayOn().value == getDisplayOff().value) {
		on = true;
	} else if (pTimeSync) {
        pTimeSync->getLocalTime(&now, &uSec);

        if (getDisplayOn().value < getDisplayOff().value) {
            on = now.tm_hour >= getDisplayOn().value && now.tm_hour < getDisplayOff().value;
        } else if (getDisplayOn().value > getDisplayOff().value) {
            on = !(now.tm_hour >= getDisplayOff().value && now.tm_hour < getDisplayOn().value);
        }
    }

    scheduledOn = on;
}

bool IPSClock::clockOn() {
    if (millis() - onOverride <= 10000) {
        return true;
    }

    bool scheduledOn = this->scheduledOn;

    if (temporaryOverride) {
        if (prevScheduleOn == scheduledOn) {
            scheduledOn = !scheduledOn;
        } else {
            temporaryOverride = false;
        }
    }

	return scheduledOn;
}

void IPSClock::setPower(bool on) {
    powerOff = !on;
    if (on && !clockOn()) {
        overrideUntilNextChange();
    }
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
        if (getClockFace().value != oldClockFace && !colorIsForNewFace && currentFaceColor() == color) {
            loadFaceColor(getClockFace());
            seenFaceColor = currentFaceColor();
            faceColorUnsaved = false;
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

        if (clockOn() || (getDimming() == DIM)) {
            tfts->claim();
            tfts->setDimming(getBrightness());
            tfts->setImageJustification(TFTs::MIDDLE_CENTER);
            tfts->setBox(tfts->width(), tfts->height());
            tfts->checkStatus();
            tfts->enableAllDisplays();
            // tfts->invalidateAllDigits();

            // Display custom data if available: 
            uint8_t customDataLength = getCustomData().value.length();
            if (customDataLength > 0 || getTimeOrDate().value != SLIDE_SHOW) {
                startFaceTint(now);
            }
            if (customDataLength > 0) {
                for (uint8_t i = 0; i < NUM_DIGITS; i++) {
                    char name[10];
                    // no letter found for this digit -> use space
                    if (i >= customDataLength) {
                        strcpy(name, "space");
                    }
                    else 
                    {
                        char value = getCustomData().value[i];
                        if (value == '_' or value == ' ') {
                            strcpy(name, "space");
                        } else if (value == ':') {
                            strcpy(name, "colon");
                        } else if (value == 'a') {
                            strcpy(name, "am");
                        } else if (value == 'p') {
                            strcpy(name, "pm"); 
                        } else if (value >= '0' && value <= '9') {
                            name[0] = value;
                            name[1] = 0;
                        } 
                        // not a digit colon or space -> show as space
                        else {
                            strcpy(name, "space");
                        }

                    }
                    uint8_t DIGITS[NUM_DIGITS] = {
                        HOURS_TENS,
                        HOURS_ONES,
                        MINUTES_TENS,
                        MINUTES_ONES,
                        SECONDS_TENS,
                        SECONDS_ONES
                    };
                    tfts->setDigit(DIGITS[i], name, TFTs::yes);
                }
            }
            // Display time: 
            else if (getTimeOrDate().value == TIME) {
                uint8_t hour = now.tm_hour;

                // refresh starting on seconds
                if (getFourDigitDisplay() == SIX) {
                    tfts->setDigit(SECONDS_ONES, digitToName[now.tm_sec % 10], TFTs::yes);
                    tfts->setDigit(SECONDS_TENS, digitToName[now.tm_sec / 10], TFTs::yes);
                    tfts->setDigit(MINUTES_ONES, digitToName[now.tm_min % 10], TFTs::yes);
                    tfts->setDigit(MINUTES_TENS, digitToName[now.tm_min / 10], TFTs::yes);
                } else {
                    if (getFourDigitDisplay() == FOUR) {
                        if (getHourFormat()) {  // true == show am/pm indicator
                            tfts->setDigit(SECONDS_ONES, hour < 12 ? "am" : "pm", TFTs::yes);
                        } else {
                            tfts->setDigit(SECONDS_ONES, "space", TFTs::yes);
                        }
                    } else if (getFourDigitDisplay() == FOUR_WITH_SLIDESHOW && now.tm_sec % 10 == 3) {
                        tfts->setShowDigits(SLIDE_SHOW);
                        tfts->setDigit(SECONDS_ONES, digitToName[random(10)], TFTs::yes);
                        tfts->setShowDigits(TIME);
                    }
                    tfts->setDigit(SECONDS_TENS, digitToName[now.tm_min % 10], TFTs::yes);
                    tfts->setDigit(MINUTES_ONES, digitToName[now.tm_min / 10], TFTs::yes);
                    if (now.tm_sec % 2 == 0) {
                        tfts->setDigit(MINUTES_TENS, "space", TFTs::yes);
                    } else {
                        tfts->setDigit(MINUTES_TENS, "colon", TFTs::yes);
                    }
                }

                if (getHourFormat()) {  // true = 12 hour display
                    if (now.tm_hour > 12) {
                        hour = now.tm_hour - 12;
                    } else if (now.tm_hour == 0) {
                        hour = 12;
                    }
                }

                tfts->setDigit(HOURS_ONES, digitToName[hour % 10], TFTs::yes);
                if (hour < 10 && !getLeadingZero().value) {
                    tfts->setDigit(HOURS_TENS, "space", TFTs::yes);
                } else {
                    tfts->setDigit(HOURS_TENS, digitToName[hour / 10], TFTs::yes);
                }
            } 
            // Display Date: 
            else if (getTimeOrDate().value == DATE) {
                uint8_t day = now.tm_mday;
                uint8_t month = now.tm_mon;
                uint8_t year = now.tm_year;

                switch (getDateFormat().value) {
                case EURO:	// DD-MM-YY
                case EURO_DOTS:	// DD.MM.YY, the same here as the digits have nothing between them
                    break;
                case USA: // MM-DD-YY
                    day = now.tm_mon;
                    month = now.tm_mday;
                    break;
                default: // YY-MM-DD
                    day = now.tm_year;
                    year = now.tm_mday;
                    break;
                }

                // refresh starting on 'seconds'
                tfts->setDigit(SECONDS_ONES, digitToName[year % 10], TFTs::yes);
                tfts->setDigit(SECONDS_TENS, digitToName[year / 10], TFTs::yes);
                tfts->setDigit(MINUTES_ONES, digitToName[month % 10], TFTs::yes);
                tfts->setDigit(MINUTES_TENS, digitToName[month / 10], TFTs::yes);
                tfts->setDigit(HOURS_ONES, digitToName[day % 10], TFTs::yes);
                tfts->setDigit(HOURS_TENS, digitToName[day / 10], TFTs::yes);
            } else if (getTimeOrDate().value == SLIDE_SHOW) {
                if (strcmp(TFTs::INVALID_DIGIT, tfts->getDigitName(SECONDS_ONES)) == 0) {
                    tfts->setDigit(SECONDS_ONES, digitToName[0], TFTs::yes);
                    tfts->setDigit(SECONDS_TENS, digitToName[1], TFTs::yes);
                    tfts->setDigit(MINUTES_ONES, digitToName[2], TFTs::yes);
                    tfts->setDigit(MINUTES_TENS, digitToName[3], TFTs::yes);
                    tfts->setDigit(HOURS_ONES, digitToName[4], TFTs::yes);
                    tfts->setDigit(HOURS_TENS, digitToName[5], TFTs::yes);
                }
                if (now.tm_sec % 10 == 0) {
                    tfts->setDigit(random(6), digitToName[random(10)], TFTs::yes);
                }
            } else {
                Serial.println("Bad display state for clock");
            }
            tfts->stopTint();
        } else {
            tfts->disableAllDisplays();
        }

        tfts->release();

        displayTimer.init(nowMs, tDelay);
    }
}
