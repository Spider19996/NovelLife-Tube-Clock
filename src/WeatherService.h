#ifndef _WEATHER_SERVICE_H
#define _WEATHER_SERVICE_H

#include <Arduino.h>
#include <time.h>

// The weather that Home Assistant sends over MQTT, see docs/mqtt.md. Any task can use it. Days are numbered
// from 5, today, down to 0.
class WeatherService {
public:
    // The forecast is split into days, so it needs the date. Until NTP or the RTC sets it, the clock
    // thinks it is 1970, or 2000 if the RTC has never been set.
    static bool timeIsSet() { return time(nullptr) > 1704067200; }   // 2024-01-01

    bool update(const char *json);  // False if it isn't readable, and everything stays as it was
    time_t getSent();       // When Home Assistant sent it, 0 if it hasn't yet
    bool isUnreadable() { return unreadable; }  // The last message
    bool isStale();         // Home Assistant sends it every hour, so something's wrong
    bool hasForecast();     // For today at least

    const char*     getIconName(int day);
    float           getHigh(int day);
    float           getLow(int day);
    int             getDayOfWeek(int day);
    float           getNowTemp();

private:
    static const uint8_t MAX_DAYS = 8;  // More than are shown, so there are enough after midnight

    struct Day {
        int32_t date;   // Days since 1970
        const char *icon;
        float high;
        float low;
    };

    struct Data {
        time_t sent = 0;
        const char *icon = NULL;
        float temp = NAN;
        uint8_t numDays = 0;
        Day days[MAX_DAYS];
    };

    Data copy();
    static const Day *find(const Data &data, int day);

    portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
    Data data;
    volatile bool unreadable = false;
};
#endif
