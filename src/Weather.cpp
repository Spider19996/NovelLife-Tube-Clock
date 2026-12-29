#include <ArduinoJson.h>
#include <WiFi.h>
#include <AsyncWiFiManager.h>

#include "TFTs.h"
#include "weather.h"
#include "ColorConversion.h"
#include "IPSClock.h"
#include "mqttBroker.h"

#include <math.h>

extern void broadcastUpdate(const BaseConfigItem& item);
extern void broadcastFSChange();
extern MQTTBroker *mqttBroker;
extern AsyncWiFiManager *wifiManager;
extern String ssid;     // The access point's
extern StringConfigItem apPassword;
const char *wifiProblem();
bool waitingForTimeWithFlatRTCBattery();

volatile unsigned long Weather::nextFetch = 0;
volatile unsigned long Weather::fetchDelay = 0;

Weather::Weather(WeatherService *weatherService) {
    this->weatherService = weatherService;
    oldIcons = getIconPack().value;
	displayTimer.init(millis(), 0);
	startLogTimer.init(millis(), 0);
}

static void formatTemp(float temp, char (&text)[10]) {
    if (isnan(temp)) {
        strcpy(text, "--");
    } else {
        snprintf(text, sizeof(text), "%.0f", round(temp));
    }
}

void Weather::drawDisplay(int index, int display, bool showDay) {
    if (!tfts->isEnabled() || IPSClock::getCustomData().value.length() > 0) {
        return;
    }
    
    char txt[10];

    TFT_eSprite &sprite = tfts->getSprite();
    if (IPSClock::getWeatherBackground()) {
        // Load 'space' glyph if any
        tfts->setShowDigits(IPSClock::TIME);
        tfts->setImageRows(TFT_HEIGHT);
        tfts->setDigit(SECONDS_ONES, "space", false);
        tfts->drawImage(SECONDS_ONES);
    } else {
        sprite.fillSprite(TFT_BLACK);
    }
    tfts->setShowDigits(IPSClock::WEATHER);

    tfts->setImageRows(128);

    uint16_t rgb565 = hsv2rgb565(getWeatherHue(), getWeatherSaturation(), getWeatherValue());

    // Dark or strongly colored text is hard to read, above all the date, so it's
    // lighter than the weather color and has a dark edge
    uint16_t TEMP_COLOR = tfts->dimColor(readable565(rgb565));
    auto drawText = [&sprite, TEMP_COLOR](const char *text, int x, int y) {
        sprite.setTextColor(TFT_BLACK);
        for (int dx = -2; dx <= 2; dx += 2) {
            for (int dy = -2; dy <= 2; dy += 2) {
                sprite.drawString(text, x + dx, y + dy);
            }
        }
        sprite.setTextColor(TEMP_COLOR);
        sprite.drawString(text, x, y);
    };
    uint16_t DAY_FG_COLOR = tfts->dimColor(TFT_GOLD);
    uint16_t DAY_BG_COLOR = tfts->dimColor(TFT_RED);
    // Monochrome icons are drawn in the weather color, but nothing else is
	tfts->setMonochromeColor(rgb565);
    tfts->setDigit(indexToScreen[display], weatherService->getIconName(index).c_str(), false);
    tfts->drawImage(indexToScreen[display]);
    tfts->setMonochromeColor(-1);

    if (index == 5) {
        sprite.setTextFont(6);
        sprite.setTextDatum(BC_DATUM);
        formatTemp(weatherService->getNowTemp(), txt);
        drawText(txt, sprite.width()/2, sprite.height()*3/4 - 2);
    }

    sprite.setTextFont(4);

    int baseline = sprite.height()-30;
    int arrowHeight = 10, arrowWidth = 10;
    int arrowPadding = 2;
    int tempInset=10;
    int textHeight = sprite.fontHeight();
    int arrowTop = baseline - textHeight + 2;

    sprite.setTextDatum(BL_DATUM);
    formatTemp(weatherService->getHigh(index), txt);
    drawText(txt, tempInset + arrowWidth + arrowPadding, baseline);

    // Draw up-arrow
    sprite.fillTriangle(tempInset, arrowTop+arrowHeight,     // bottom left
                tempInset+arrowWidth, arrowTop+arrowHeight,  // bottom right
                tempInset+arrowWidth/2, arrowTop,            // top-center
                TEMP_COLOR);


    formatTemp(weatherService->getLow(index), txt);
    int textWidth=sprite.textWidth(txt, 4);
    sprite.setTextDatum(BL_DATUM);
    drawText(txt, sprite.width() - tempInset - textWidth, baseline);

    // Draw down-arrow
    int arrowLeft = sprite.width() - tempInset - textWidth - arrowPadding - arrowWidth;

    sprite.fillTriangle(arrowLeft, arrowTop,        // top left
            arrowLeft + arrowWidth, arrowTop,       // top right
            arrowLeft + arrowWidth/2, arrowTop+arrowHeight, // bottom center
            TEMP_COLOR);


    if (showDay) {
        sprite.setTextDatum(BC_DATUM);
        sprite.fillRect(0, sprite.height() - 26, sprite.width(), 26, DAY_BG_COLOR);
        sprite.setTextColor(DAY_FG_COLOR);
        if (index == 5)     // today
            sprite.drawString("Heute", sprite.width()/2, sprite.height() + 2);
        else {
            int dow = weatherService->getDayOfWeek(index);
            if (dow >= 0) {
                sprite.drawString(daysOfWeek[dow], sprite.width()/2, sprite.height() + 2);
            } else {
                sprite.drawString("Unbekannt", sprite.width()/2, sprite.height() + 2);
            }
        }
    } else {
        struct tm now;
        suseconds_t uSec;
        pTimeSync->getLocalTime(&now, &uSec);

        sprintf(txt, "%02d.%02d.%02d", now.tm_mday, now.tm_mon, now.tm_year % 100);

        sprite.setTextDatum(BC_DATUM);

        drawText(txt, sprite.width()/2, sprite.height()-4);
    }

    sprite.pushSprite(0, 0);
}

void Weather::fetched(bool success) {
    hasForecast = hasForecast || success;
    fetchFailed = !success;
    _redraw = true;     // Even a failed update can have changed part of the forecast
}

// Until there's a forecast to show, and whenever the access point is on, as it says how to join it. If it covers
// a digit rather than the weather, only for a minute once there's Wi-Fi, as there may never be a forecast, such
// as without an API key.
bool Weather::showStartLog(bool coversDigit) {
    static const unsigned long MAX_ON_DIGIT_MS = 60000;

    bool offline = wifiManager->isAP() || (!hasForecast && !WiFi.isConnected());
    if (offline) {
        lastOffline = millis();
    }

    bool show = (offline || (!hasForecast && (!coversDigit || millis() - lastOffline < MAX_ON_DIGIT_MS)))
        && tfts->isEnabled() && IPSClock::getCustomData().value.length() == 0;
    if (show) {
        drawStartLog();
    } else if (startLogShown) {
        _redraw = true;
    }
    startLogShown = show;
    return show;
}

// The chip knows it by itself, so this doesn't need the connection log
static const char *startReason() {
    switch (esp_reset_reason()) {
        case ESP_RST_PANIC:
        case ESP_RST_INT_WDT:
        case ESP_RST_TASK_WDT:
        case ESP_RST_WDT:
            return "Absturz!";
        case ESP_RST_BROWNOUT:
            return "Unterspannung!";
        case ESP_RST_POWERON:
            return "Kaltstart";
        default:
            return "Neustart";
    }
}

// From 0 to 1, when the weather is fetched: a quarter each for Wi-Fi and the time, and the rest is the wait
float Weather::startProgress(unsigned long nowMs) {
    if (!WiFi.isConnected()) {
        return 0;
    }
    if (!WeatherService::timeIsSet()) {
        return 0.25;
    }
    long left = nextFetch - nowMs;
    float waited = left <= 0 || fetchDelay == 0 ? 1 : 1 - (float)left / fetchDelay;
    return 0.5 + constrain(waited, 0.0f, 1.0f) / 2;
}

// How far the clock has got with starting, line by line like on a terminal. Call it often. It stops at the
// first thing the clock is still waiting for.
void Weather::drawStartLog() {
    static const uint8_t FRAMES_PER_LINE = 3;
    static const uint8_t MAX_ARROWS = 12;
    static const int8_t WEAK_SIGNAL = -75;  // dBm
    static const uint8_t BAR_HEIGHT = 8;

    unsigned long nowMs = millis();
    if (!startLogTimer.expired(nowMs)) {
        return;
    }
    startLogTimer.init(nowMs, 200);
    startLogFrame++;

    tfts->claim();
    tfts->setDimming(IPSClock::getBrightnessConfig());
    TFT_eSprite &sprite = tfts->getSprite();
    sprite.fillSprite(TFT_BLACK);
    sprite.setTextFont(2);
    sprite.setCursor(0, 0);

    unsigned int lines = startLogFrame / FRAMES_PER_LINE;   // To show so far
    auto hasRoom = [&]() { return sprite.getCursorY() + sprite.fontHeight() <= sprite.height(); };
    auto print = [&](uint16_t color, const String &text) {
        if (lines == 0 || !hasRoom()) {
            return false;
        }
        lines--;
        sprite.setTextColor(tfts->dimColor(color));
        // The library rounds the width of a character up, so it would wrap some lines that just fit
        sprite.setTextWrap(sprite.textWidth(text) > sprite.width(), true);
        sprite.println(text);
        sprite.setTextWrap(true, true);
        return true;
    };
    // Cuts off what's only nice to know. What's needed whole, such as a password or an address, is wrapped.
    auto fit = [&](String text) {
        while (sprite.textWidth(text) > sprite.width()) {
            text.remove(text.length() - 1);
        }
        return text;
    };

    // Always on one line, if need be without what's around the address
    auto url = [&](const IPAddress &address) {
        String text = "http://" + address.toString() + "/";
        return sprite.textWidth(text) > sprite.width() ? address.toString() : text;
    };

    // Whether there's something to wait for below the last line. The font only has ASCII.
    auto printLines = [&]() {
        // How to join the access point comes first, so nothing can push it off the display
        if (wifiManager->isAP()) {
            if (!print(TFT_CYAN, "Setup-WLAN:") || !print(TFT_WHITE, ssid)
                    || !print(TFT_CYAN, "Passwort:") || !print(TFT_WHITE, apPassword.value)
                    || !print(TFT_CYAN, "Im Browser:") || !print(TFT_WHITE, url(WiFi.softAPIP()))) {
                return false;
            }
        } else if (!hasForecast) {
            if (!print(TFT_WHITE, "Uhr startet...") || !print(TFT_GOLD, "Version " FIRMWARE_VERSION)
                    || !print(TFT_RED, startReason())
                    || !print(TFT_PINK, fit("Blatt: " + IPSClock::getClockFace().value))
                    || !print(TFT_PINK, fit("Icons: " + getIconPack().value))) {
                return false;
            }
        }

        if (WiFi.isConnected()) {
            int8_t signal = WiFi.RSSI();
            if (!print(TFT_GREEN, "WLAN verbunden!") || !print(TFT_WHITE, fit(WiFi.SSID()))
                    || !print(TFT_WHITE, url(WiFi.localIP()))
                    || !print(signal < WEAK_SIGNAL ? TFT_RED : TFT_SKYBLUE, "Signal " + String(signal) + " dBm")) {
                return false;
            }
        } else {
            if (!print(TFT_GREENYELLOW, "WLAN verbinden...")) {
                return false;
            }
            const char *problem = wifiProblem();
            if (problem != NULL && !print(TFT_RED, problem)) {
                return false;
            }
        }

        // The weather isn't fetched while it's on
        if (wifiManager->isAP()) {
            return !waitingForTimeWithFlatRTCBattery() || print(TFT_RED, "RTC-Batterie leer?");
        }
        if (!WiFi.isConnected()) {
            return true;
        }

        if (!WeatherService::timeIsSet()) {
            return print(TFT_MAGENTA, "Uhrzeit holen...");
        }
        if (!print(TFT_MAGENTA, "Uhrzeit fertig!")) {
            return false;
        }

        // The weather doesn't wait for it
        if (mqttBroker->isConfigured()) {
            bool shown = mqttBroker->isConnected() ? print(TFT_ORANGE, "MQTT verbunden!")
                : mqttBroker->hasProblem() ? print(TFT_RED, "MQTT-Fehler!")
                : print(TFT_ORANGE, "MQTT verbinden...");
            if (!shown) {
                return false;
            }
        }

        if (WeatherService::getWeatherToken().value.length() == 0) {
            print(TFT_RED, "API-Key fehlt!");
            return false;
        }
        if (fetchFailed && !print(TFT_RED, "Wetter-Fehler!")) {
            return false;
        }
        return print(TFT_CYAN, "Wetter laden...");
    };

    bool waiting = printLines();
    // The weather isn't fetched while the access point is on, or without a key
    if (!wifiManager->isAP() && WeatherService::getWeatherToken().value.length() > 0) {
        int top = sprite.height() - BAR_HEIGHT;
        uint16_t color = tfts->dimColor(TFT_GREEN);
        sprite.drawRect(0, top, sprite.width(), BAR_HEIGHT, color);
        float progress = startProgress(nowMs);
        sprite.fillRect(2, top + 2, (sprite.width() - 4) * progress, BAR_HEIGHT - 4, color);

        String percent = String((int)(progress * 100)) + "%";
        sprite.setTextColor(color);
        sprite.setCursor((sprite.width() - sprite.textWidth(percent)) / 2, top - sprite.fontHeight() - 2);
        sprite.print(percent);
    } else if (waiting && hasRoom()) {
        sprite.setTextColor(tfts->dimColor(TFT_YELLOW));
        for (uint8_t i = 0; i < startLogFrame % (MAX_ARROWS + 1); i++) {
            sprite.print('>');
        }
    }

    tfts->chip_select.setDigit(SECONDS_ONES);
    tfts->pushAroundStatus(sprite);
    tfts->release();
}

void Weather::drawSingleDay(uint8_t dimming, int day, int display) {
    // Nothing can be drawn while the displays are off or show custom data, so redraw once they don't
    if (!tfts->isEnabled() || IPSClock::getCustomData().value.length() > 0) {
        _redraw = true;
        return;
    }

    // It shows the date too, so redraw when that changes. Checking every 10 seconds is soon enough.
    unsigned long nowMs = millis();
    if (dateTimer.expired(nowMs)) {
        dateTimer.init(nowMs, 10000);

        struct tm now;
        suseconds_t uSec;
        pTimeSync->getLocalTime(&now, &uSec);
        if (now.tm_mday != shownDay) {
            shownDay = now.tm_mday;
            _redraw = true;
        }
    }

    if (preDraw(dimming, 60000)) {
        // day is indexed from 0 thru 5 with 0 being today
        drawDisplay(5-day, display, false);

        postDraw();
    }
}

void Weather::checkIconPack() {
    if (reloadIcons || getIconPack().value != oldIcons) {
        reloadIcons = false;
        getIconPack() = imageUnpacker->unpackImages("/ips/weather/", "/ips/weather_cache", getIconPack(), oldIcons);
		getIconPack().put();
		broadcastUpdate(getIconPack());
        broadcastFSChange();
        oldIcons = getIconPack();
        tfts->claim();
        tfts->invalidateAllDigits();
        tfts->release();
        _redraw = true;
    }
}

/*
 * Returns true, with the displays claimed, if it is time to redraw.
 * Redraws are requested when the weather, its colors or background, the brightness or the date change, or
 * something else was drawn over it, so the timer is just a backstop.
 */
bool Weather::preDraw(uint8_t dimming, unsigned long redrawMs) {
    unsigned long nowMs = millis();

    bool background = IPSClock::getWeatherBackground();
    if (_redraw || dimming != lastDimming || background != lastBackground || displayTimer.expired(nowMs)) {
        _redraw = false;
        lastDimming = dimming;
        lastBackground = background;

        tfts->claim();
    	tfts->setShowDigits(IPSClock::WEATHER);
        tfts->setDimming(dimming);

        displayTimer.init(nowMs, redrawMs);

        return true;
    }

    return false;
}

void Weather::postDraw() {
    tfts->release();
}

void Weather::loop(uint8_t dimming) {
    // Drawing turns the displays on, e.g. after the blank screen saver or the hours the clock is off
    if (!tfts->isEnabled()) {
        _redraw = true;
    }

    if (preDraw(dimming, 60000)) {
        tfts->checkStatus();
        tfts->enableAllDisplays();

        for (int i=0; i<6; i++) {
            if (!startLogShown || indexToScreen[i] != SECONDS_ONES) {
                drawDisplay(i, i);
            }
        }

        postDraw();
   }
}

