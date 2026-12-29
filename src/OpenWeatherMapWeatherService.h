#ifndef _IPSCLOCK_WEATHER_SERVICE_OWM
#define _IPSCLOCK_WEATHER_SERVICE_OWM

#include <WiFiClientSecure.h>
#include <ConfigItem.h>
#include <ArduinoJson.h>

#include "WeatherService.h"

class OpenWeatherMapWeatherService : public WeatherService {
public:
    OpenWeatherMapWeatherService();
    virtual ~OpenWeatherMapWeatherService() {}

    virtual bool            getWeatherInfo();
    virtual const char*     getProblem() { return problem; }
    virtual const char*     getShortProblem() { return shortProblem; }
    virtual int             getHTTPError() { return httpError; }
    virtual const String&   getIconName(int day);
    virtual float           getHigh(int day);
    virtual float           getLow(int day);
    virtual int             getDayOfWeek(int day);
    virtual float           getNowTemp();

private:
    bool sendRequest(WiFiClientSecure &client, const char *request, int count);
    bool getCurrentWeatherInfo(WiFiClientSecure &client);
    bool getForecastWeatherInfo(WiFiClientSecure &client, int count);

    JsonDocument todayFilter;
    JsonDocument forecastFilter;

    String iconNames[6] {
        String("unknown"),
        String("unknown"),
        String("unknown"),
        String("unknown"),
        String("unknown"),
        String("unknown")
    };

    int days[6] {
        -1, -1, -1, -1, -1, -1
    };

    float temp_min[6] {
        NAN, NAN, NAN, NAN, NAN, NAN
    };

    float temp_max[6] {
        NAN, NAN, NAN, NAN, NAN, NAN
    };

    float temp = NAN;

    void setProblem(const char *text, const char *shortText) {
        problem = text;
        shortProblem = shortText;
    }

    const char *problem = "";
    const char *shortProblem = "";
    volatile int httpError = 0;
};
#endif