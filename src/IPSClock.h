#ifndef _IPS_CLOCK_H
#define _IPS_CLOCK_H

#include <ConfigItem.h>
#include <TimeSync.h>

#include "ClockTimer.h"
#include "ImageUnpacker.h"
#include "IRAMPtrArray.h"

class IPSClock {
public:
    enum TimeOrDate {
        TIME = 0,
        DATE,
        WEATHER
    };

    enum DateFormat {
        EURO = 0,
        USA,
        ISO,
        EURO_DOTS
    };

    enum Display {
        SIX = 0,
        FOUR,
        FOUR_WITH_WEATHER
    };

    IPSClock();

    static IntConfigItem& getTimeOrDate() { static IntConfigItem time_or_date("time_or_date", TIME); return time_or_date; }	// time
    static ByteConfigItem& getDateFormat() { static ByteConfigItem date_format("date_format", USA); return date_format; }			// A DateFormat
    static BooleanConfigItem& getHourFormat() { static BooleanConfigItem hour_format("hour_format", true); return hour_format; }	// 12/24 hour
    static ByteConfigItem& getFourDigitDisplay() { static ByteConfigItem four_digit_display("four_digit_display", FOUR_WITH_WEATHER); return four_digit_display; }	// 6 or 4 digit clock or 4 digits + weather
    static BooleanConfigItem& getLeadingZero() { static BooleanConfigItem leading_zero("leading_zero", true); return leading_zero; }	//
    static StringConfigItem& getClockFace() { static StringConfigItem clock_face("clock_face", 25, "original"); return clock_face; }	// <clock_face>.tar.gz, max length is 31
    static StringConfigItem& getTimeZone() { static StringConfigItem time_zone("time_zone", 63, "EST5EDT,M3.2.0,M11.1.0"); return time_zone; }	// POSIX timezone format
    static ByteConfigItem& getBrightnessConfig() { static ByteConfigItem brightness_config("brightness_config", 255); return brightness_config; }
    static StringConfigItem& getCustomData() { static StringConfigItem custom_data("custom_data", 10, ""); return custom_data; }	// Custom data for MQTT
    static ByteConfigItem& getDisplayCycle() { static ByteConfigItem display_cycle("display_cycle", 0); return display_cycle; }	// Seconds on each of time, date and weather, 0 to stay on one
    // The clock face in one color, a different one on each display, or a random one for each new digit. Not the weather.
    enum FaceTint { ORIGINAL, ONE_COLOR, RAINBOW, RANDOM };
    static ByteConfigItem& getFaceTint() { static ByteConfigItem face_tint("face_tint", ORIGINAL); return face_tint; }
    static ByteConfigItem& getFaceHue() { static ByteConfigItem face_hue("face_hue", 20); return face_hue; }
    static ByteConfigItem& getFaceSaturation() { static ByteConfigItem face_saturation("face_saturation", 255); return face_saturation; }
    static ByteConfigItem& getFaceValue() { static ByteConfigItem face_value("face_value", 255); return face_value; }
    static bool setCustomData(const String &value);

    void init();
    void loop();
    void checkIconPack();
    static void forgetFaceColor(const String &face);    // Its file was deleted
    void reloadClockFace() { reloadFace = true; }   // Unpack the clock face again, e.g. after it was replaced
    void setTimeSync(TimeSync *pTimeSync) { this->pTimeSync = pTimeSync; }
    void setImageUnpacker(ImageUnpacker *imageUnpacker) { this->imageUnpacker = imageUnpacker; }

    // The displays, for Home Assistant. The LEDs have a switch of their own, but come back on with the displays if a
    // button switched them off too. Stays off until it's turned on or restarts.
    void setPower(bool on) { powerOff = !on; if (on) { ledsOff = false; } }
    bool isPoweredOff() { return powerOff; }
    // The displays and the LEDs, for the buttons
    void switchOff() { powerOff = true; ledsOff = true; }
    void switchLEDsOn() { ledsOff = false; }
    bool ledsOn() { return !ledsOff; }
private:
    static IRAMPtrArray<const char*> digitToName;

    ClockTimer::Timer displayTimer;
    String oldClockFace;
    bool reloadFace = false;
    // Each clock face keeps its color, see checkIconPack()
    uint32_t seenFaceColor = 0;
    unsigned long faceColorChanged = 0;
    bool faceColorUnsaved = true;   // Saved once after starting too, if it's new
	TimeSync *pTimeSync = 0;
    ImageUnpacker *imageUnpacker;
    volatile bool powerOff = false;
    volatile bool ledsOff = false;
};

#endif