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
extern volatile uint8_t wifiErrorCode;
bool waitingForTimeWithFlatRTCBattery();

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
        snprintf(text, sizeof(text), "%d", (int)roundf(temp));   // Never "-0"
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
    tfts->setDigit(indexToScreen[display], weatherService->getIconName(index), false);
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

// Until it has run through and there's a forecast to show, which can come first, and whenever the access point is
// on, as it says how to join it. If it covers a digit rather than the weather, only for a minute once there's
// Wi-Fi, as there may never be a forecast, such as without a broker.
bool Weather::showStartLog(bool coversDigit) {
    static const unsigned long MAX_ON_DIGIT_MS = 60000;
    static const uint8_t FULL_BAR_FRAMES = 8;   // 1.6 s, long enough to see that it got there

    bool offline = wifiManager->isAP() || (!startLogOver && !WiFi.isConnected());
    if (offline) {
        lastOffline = millis();
    }

    bool show = (offline || (!startLogOver && (!coversDigit || millis() - lastOffline < MAX_ON_DIGIT_MS)))
        && tfts->isEnabled() && IPSClock::getCustomData().value.length() == 0;
    if (weatherService->hasForecast() && !wifiManager->isAP() && ((startLogDone && fullBarFrames >= FULL_BAR_FRAMES) || !show)) {
        startLogOver = true;
        show = false;
    }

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

// How far the clock has got with starting, line by line like on a terminal. Call it often. It stops at the
// first thing the clock is still waiting for. If the access point is on, how to join it follows on a page of
// its own, once the log has shown everything it can.
void Weather::drawStartLog() {
    static const uint8_t FRAMES_PER_LINE = 3;
    static const int8_t WEAK_SIGNAL = -75;  // dBm
    static const uint8_t BAR_HEIGHT = 8;

    unsigned long nowMs = millis();
    if (!startLogTimer.expired(nowMs)) {
        return;
    }
    startLogTimer.init(nowMs, 200);
    startLogFrame++;

    static const uint8_t PAUSE_FRAMES = 10;     // To read the last line before the page replaces the log
    if (!wifiManager->isAP()) {
        accessPointPage = false;
        accessPointOff = startLogFrame;
    } else if (startLogOver || (startLogDone && startLogFrame - startLogChanged >= PAUSE_FRAMES
            && startLogFrame - accessPointOff >= PAUSE_FRAMES)) {
        accessPointPage = true;
    }

    tfts->claim();
    tfts->setDimming(IPSClock::getBrightnessConfig());
    TFT_eSprite &sprite = tfts->getSprite();
    sprite.fillSprite(TFT_BLACK);
    sprite.setTextFont(2);
    sprite.setCursor(0, 0);

    // One more at a time, also when several things are ready at once
    if (!startLogDone && startLogFrame - startLogChanged >= FRAMES_PER_LINE) {
        startLogLines++;
        startLogChanged = startLogFrame;
    }
    unsigned int lines = accessPointPage ? UINT_MAX : startLogLines;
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

    // What the bar says instead of the percentage if something failed: why, and below it the code the Wi-Fi
    // chip or the MQTT broker gave for it, if any
    const char *reason = NULL;
    String error;
    auto wifiError = [&]() {
        reason = wifiProblem();
        char text[16];
        snprintf(text, sizeof(text), wifiErrorCode != 0 ? "Fehler 0x%02X" : "Fehler", wifiErrorCode);
        error = text;
    };

    // Home Assistant's message is kept by the broker, so it comes right after connecting
    static const unsigned long MAX_WEATHER_WAIT_MS = 15000;
    const bool hasForecast = weatherService->hasForecast();
    if (!mqttBroker->isConnected()) {
        lastMqttOffline = nowMs;
    }
    const char *weatherProblem = !mqttBroker->isConfigured() ? "Broker fehlt!"
        : weatherService->isUnreadable() ? "Nicht lesbar!"
        : hasForecast || nowMs - lastMqttOffline < MAX_WEATHER_WAIT_MS ? NULL
        : weatherService->getSent() != 0 ? "Veraltet!" : "Nichts von HA!";

    // The font only has ASCII
    auto printLines = [&]() {
        // The one case with a line too many for the reason to fit below, so the first one scrolls off
        if (startLogLines > 12 && WiFi.isConnected() && !wifiManager->isAP() && !hasForecast && weatherProblem != NULL
                && mqttBroker->isConnected()) {
            lines--;
        } else if (!print(TFT_WHITE, "Uhr startet...")) {
            return;
        }
        if (!print(TFT_GOLD, "Version " FIRMWARE_VERSION)
                || !print(TFT_RED, startReason())
                || !print(TFT_PINK, fit("Blatt: " + IPSClock::getClockFace().value))
                || !print(TFT_PINK, fit("Icons: " + getIconPack().value))) {
            return;
        }

        if (WiFi.isConnected()) {
            int8_t signal = WiFi.RSSI();
            if (!print(TFT_GREEN, "WLAN verbunden!") || !print(TFT_WHITE, fit(WiFi.SSID()))
                    || !print(TFT_WHITE, url(WiFi.localIP()))
                    || !print(signal < WEAK_SIGNAL ? TFT_RED : TFT_SKYBLUE, "Signal " + String(signal) + " dBm")) {
                return;
            }
        } else {
            if (!print(TFT_GREENYELLOW, "WLAN verbinden...")) {
                return;
            }
            if (wifiProblem() != NULL) {
                if (!print(TFT_RED, "WLAN-Fehler!")) {
                    return;
                }
                wifiError();
            }
        }

        if (!WiFi.isConnected() && !wifiManager->isAP()) {
            return;     // Still trying
        }

        if (WeatherService::timeIsSet()) {
            if (!print(TFT_MAGENTA, "Uhrzeit fertig!")) {
                return;
            }
        } else if (WiFi.isConnected()) {
            print(TFT_MAGENTA, "Uhrzeit holen...");
            return;
        } else if (!print(TFT_RED, "Uhrzeit fehlt!")
                || (waitingForTimeWithFlatRTCBattery() && !print(TFT_RED, "RTC-Batterie leer?"))) {
            return;
        }

        if (WiFi.isConnected() && mqttBroker->isConfigured()) {
            bool shown = mqttBroker->isConnected() ? print(TFT_ORANGE, "MQTT verbunden!")
                : mqttBroker->hasProblem() ? print(TFT_RED, "MQTT-Fehler!")
                : print(TFT_ORANGE, "MQTT verbinden...");
            if (!shown) {
                return;
            }
            if (!mqttBroker->isConnected() && !hasForecast && !wifiManager->isAP()) {
                if (mqttBroker->hasProblem()) {
                    reason = mqttBroker->getShortProblem();
                    char text[16];
                    snprintf(text, sizeof(text), mqttBroker->getProblemCode() != 0 ? "Fehler 0x%02X" : "Fehler", mqttBroker->getProblemCode());
                    error = text;
                }
                return;     // The weather comes from there
            }
        }

        // There's no MQTT while it's on
        if (wifiManager->isAP()) {
            print(TFT_CYAN, "Setup-WLAN an!");
            return;
        }

        if (hasForecast) {
            print(TFT_CYAN, "Wetter fertig!");
            return;
        }
        if (mqttBroker->isConfigured() && !print(TFT_CYAN, "Wetter laden...")) {
            return;
        }
        if (weatherProblem != NULL && print(TFT_RED, "Wetter-Fehler!")) {
            reason = weatherProblem;
            error = "Fehler";
        }
    };

    const int barTop = sprite.height() - BAR_HEIGHT;
    const int barTextTop = barTop - sprite.fontHeight() - 2;
    auto printCentered = [&](uint16_t color, const String &text, int top) {
        sprite.setTextColor(tfts->dimColor(color));
        sprite.setCursor((sprite.width() - sprite.textWidth(text)) / 2, top);
        sprite.print(text);
    };

    // Even the longest name and password leave room for all of it but the bar
    auto printAccessPoint = [&]() {
        auto gap = [&]() { sprite.setCursor(0, sprite.getCursorY() + sprite.fontHeight() / 2); };
        print(TFT_CYAN, "Setup-WLAN:");
        print(TFT_WHITE, ssid);
        gap();
        print(TFT_CYAN, "Passwort:");
        print(TFT_WHITE, apPassword.value);
        gap();
        print(TFT_CYAN, "Im Browser:");
        print(TFT_WHITE, url(WiFi.softAPIP()));

        // At the bottom, whether the clock could join a network by now
        int bottom = sprite.height() - sprite.fontHeight();
        if (WiFi.isConnected()) {
            printCentered(TFT_GREEN, "WLAN verbunden!", bottom);
        } else if (wifiProblem() != NULL) {
            if (sprite.getCursorY() <= barTextTop - sprite.fontHeight()) {
                wifiError();
            } else {
                printCentered(TFT_RED, wifiProblem(), bottom);
            }
        }
    };

    if (accessPointPage) {
        printAccessPoint();
    } else {
        printLines();
        startLogDone = lines > 0;
    }

    // There's no weather while the access point is on, so then it's only for errors
    bool failed = error.length() > 0;
    if (failed || !wifiManager->isAP()) {
        uint16_t color = tfts->dimColor(failed ? TFT_RED : TFT_GREEN);
        sprite.drawRect(0, barTop, sprite.width(), BAR_HEIGHT, color);
        // It moves on a bit with each line, and rushes to the end once there's nothing left to wait for
        const uint8_t allLines = mqttBroker->isConfigured() ? 12 : 11;
        bool finished = hasForecast && startLogDone;
        float progress = finished ? 1 : failed ? 0 : min(startLogLines - lines, (unsigned int)allLines) / (allLines + 1.0f);
        shownProgress = max(shownProgress, min(progress, shownProgress + (finished ? 0.12f : 0.04f)));
        if (shownProgress >= 1) {
            fullBarFrames++;
        }
        sprite.fillRect(2, barTop + 2, (sprite.width() - 4) * shownProgress, BAR_HEIGHT - 4, color);

        if (reason != NULL) {
            printCentered(TFT_RED, reason, barTextTop - sprite.fontHeight());
        }
        printCentered(failed ? TFT_RED : TFT_GREEN, failed ? error : String((int)(shownProgress * 100)) + "%", barTextTop);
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

