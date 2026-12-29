#ifndef _IPSCLOCK_WEATHER
#define _IPSCLOCK_WEATHER

#include <WiFiClientSecure.h>
#include <ConfigItem.h>
#include <TimeSync.h>

#include "ClockTimer.h"
#include "WeatherService.h"
#include "ImageUnpacker.h"

class Weather {
public:
    Weather(WeatherService *weatherService);

    static StringConfigItem& getIconPack() { static StringConfigItem weather_icons("weather_icons", 25, "Pixel_Weather"); return weather_icons; }	// <weather_icons>.tar.gz, max length is 31
    static IntConfigItem& getWeatherHue() { static IntConfigItem weather_hue("weather_hue", 20); return weather_hue; }
    static ByteConfigItem& getWeatherSaturation() { static ByteConfigItem weather_saturation("weather_saturation", 166); return weather_saturation; }
    static ByteConfigItem& getWeatherValue() { static ByteConfigItem weather_value("weather_value", 250); return weather_value; }

    void setImageUnpacker(ImageUnpacker *imageUnpacker) { this->imageUnpacker = imageUnpacker; }
    void setTimeSync(TimeSync *pTimeSync) { this->pTimeSync = pTimeSync; }
    void checkIconPack();
    void reloadIconPack() { reloadIcons = true; }   // Unpack the icon pack again, e.g. after it was replaced

    void loop(uint8_t dimming);
    void drawSingleDay(uint8_t dimming, int day, int display);
    // On the display on the right, whatever the others show. False if it's no longer needed.
    bool showStartLog(bool coversDigit);
    bool isStartLogShown() { return startLogShown; }
    void redraw() { _redraw = true; }
    void fetched(bool success);     // A forecast, or it failed
private:
    const int indexToScreen[NUM_DIGITS] = {
        SECONDS_ONES,
        SECONDS_TENS,
        MINUTES_ONES,
        MINUTES_TENS,
        HOURS_ONES,
        HOURS_TENS
    };
    
    const char *daysOfWeek[7] = {
        "Sonntag",
        "Montag",
        "Dienstag",
        "Mittwoch",
        "Donnerstag",
        "Freitag",
        "Samstag"
    };

    void drawStartLog();
    void drawDisplay(int index, int display, bool showDay = true);
    bool preDraw(uint8_t dimming, unsigned long redrawMs);
    void postDraw();

    WeatherService *weatherService;
    String oldIcons;
    bool reloadIcons = false;
    ClockTimer::Timer displayTimer;
    ClockTimer::Timer dateTimer;
    int shownDay = -1;      // Day of the month drawSingleDay() last saw
    ImageUnpacker *imageUnpacker;
    bool _redraw = false;
    volatile bool hasForecast = false;
    volatile bool fetchFailed = false;  // The last time
    ClockTimer::Timer startLogTimer;
    unsigned int startLogFrame = 0;
    unsigned int startLogChanged = 0;   // The frame of the last new line
    unsigned int startLogLines = 0;     // To show so far
    bool startLogDone = false;  // Nothing more to show for now
    float shownProgress = 0;
    uint8_t fullBarFrames = 0;
    bool startLogOver = false;  // For good
    bool accessPointPage = false;
    unsigned int accessPointOff = 0;    // The last frame it was
    bool startLogShown = false;
    unsigned long lastOffline = 0;
    uint8_t lastDimming = 0;
    bool lastBackground = true;
	TimeSync *pTimeSync = 0;
};
#endif