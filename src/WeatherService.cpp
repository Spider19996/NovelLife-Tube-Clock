#include "WeatherService.h"

#include <ArduinoJson.h>
#include <math.h>

static const time_t MAX_AGE = 3 * 60 * 60;

// Home Assistant's conditions, and the icons of the packs, which are named like OpenWeatherMap's
static const struct {
    const char *condition;
    const char *icon;
} icons[] = {
    { "clear-night", "01n" }, { "sunny", "01d" }, { "partlycloudy", "02d" }, { "windy", "03d" },
    { "cloudy", "04d" }, { "windy-variant", "04d" }, { "pouring", "09d" }, { "rainy", "10d" },
    { "lightning", "11d" }, { "lightning-rainy", "11d" }, { "hail", "13d" }, { "snowy", "13d" },
    { "snowy-rainy", "13d" }, { "fog", "50d" }
};

static const char *findIcon(const char *condition) {
    for (const auto &entry : icons) {
        if (condition != NULL && strcmp(condition, entry.condition) == 0) {
            return entry.icon;
        }
    }
    return "unknown";
}

// Days since 1970, see https://howardhinnant.github.io/date_algorithms.html
static int32_t dayNumber(int year, int month, int day) {
    year -= month <= 2;
    int32_t era = year / 400;
    int32_t yearOfEra = year - era * 400;
    int32_t dayOfYear = (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;
    return era * 146097 + yearOfEra * 365 + yearOfEra / 4 - yearOfEra / 100 + dayOfYear - 719468;
}

static int32_t today() {
    time_t now = time(nullptr);
    struct tm local;
    localtime_r(&now, &local);
    return dayNumber(local.tm_year + 1900, local.tm_mon + 1, local.tm_mday);
}

bool WeatherService::update(const char *json) {
    JsonDocument doc;
    unreadable = deserializeJson(doc, json) || !doc["sent"].is<time_t>() || !doc["days"].is<JsonArray>();
    if (unreadable) {
        return false;
    }

    Data next;
    next.sent = doc["sent"];
    next.temp = doc["temp"] | NAN;
    if (doc["condition"].is<const char*>()) {
        next.icon = findIcon(doc["condition"]);
    }

    // Each is [date, condition, high, low]
    for (JsonArray day : doc["days"].as<JsonArray>()) {
        const char *date = day[0] | "";
        if (next.numDays < MAX_DAYS && strlen(date) >= 10) {
            next.days[next.numDays++] = { dayNumber(atoi(date), atoi(date + 5), atoi(date + 8)), findIcon(day[1]), day[2] | NAN, day[3] | NAN };
        }
    }

    portENTER_CRITICAL(&lock);
    data = next;
    portEXIT_CRITICAL(&lock);
    return true;
}

WeatherService::Data WeatherService::copy() {
    portENTER_CRITICAL(&lock);
    Data result = data;
    portEXIT_CRITICAL(&lock);
    return result;
}

const WeatherService::Day *WeatherService::find(const Data &data, int day) {
    if (timeIsSet()) {
        int32_t date = today() + 5 - day;
        for (uint8_t i = 0; i < data.numDays; i++) {
            if (data.days[i].date == date) {
                return &data.days[i];
            }
        }
    }
    return NULL;
}

time_t WeatherService::getSent() {
    return copy().sent;
}

bool WeatherService::isStale() {
    return time(nullptr) - getSent() > MAX_AGE;
}

bool WeatherService::hasForecast() {
    return find(copy(), 5) != NULL;
}

const char* WeatherService::getIconName(int day) {
    Data data = copy();
    // Today's is how it is now
    if (day == 5 && data.icon != NULL && !isStale()) {
        return data.icon;
    }
    const Day *found = find(data, day);
    return found != NULL ? found->icon : "unknown";
}

float WeatherService::getHigh(int day) {
    Data data = copy();
    const Day *found = find(data, day);
    return found != NULL ? found->high : NAN;
}

float WeatherService::getLow(int day) {
    Data data = copy();
    const Day *found = find(data, day);
    return found != NULL ? found->low : NAN;
}

int WeatherService::getDayOfWeek(int day) {
    return timeIsSet() ? (today() + 5 - day + 4) % 7 : -1;  // 1970 started on a Thursday
}

float WeatherService::getNowTemp() {
    return isStale() ? NAN : copy().temp;
}
