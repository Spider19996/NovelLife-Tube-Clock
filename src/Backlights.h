#ifndef BACKLIGHTS_H
#define BACKLIGHTS_H

#include "GLOBAL_DEFINES.h"

#include <stdint.h>
#include <ConfigItem.h>
#include <NeoPixelBus.h>

#define NUM_LEDS NUM_DIGITS

// The LEDs behind the displays, numbered like the digits in GLOBAL_DEFINES.h
class Backlights {
public:
  enum patterns { dark, test, constant, rainbow, pulse, breath, aurora, num_patterns };

  static ByteConfigItem& getLEDPattern() { static ByteConfigItem led_pattern("led_pattern", 3); return led_pattern; }
  static IntConfigItem& getLEDHue() { static IntConfigItem led_hue("led_hue", 85); return led_hue; }
  static ByteConfigItem& getLEDValue() { static ByteConfigItem led_value("led_value", 255); return led_value; }
  static ByteConfigItem& getLEDSaturation() { static ByteConfigItem led_saturation("led_saturation", 255); return led_saturation; }
  static ByteConfigItem& getBreathPerMin() { static ByteConfigItem breath_per_min("breath_per_min", 10); return breath_per_min; }
  static ByteConfigItem& getHuePerLed() { static ByteConfigItem hue_per_led("hue_per_led", 10); return hue_per_led; }

  static byte lastPattern;		// To go back to when they're turned on again

  void begin();
  void loop();

  void setOn(bool on) { off = !on; }

private:
  bool off = false;

  NeoPixelBus <NeoGrbFeature, Neo800KbpsMethod> *pixels = nullptr;
  NeoGamma<NeoGammaTableMethod> colorGamma;

  // Pattern methods
  void huesPattern(uint8_t huePerLed);
  void pulsePattern();
  void breathPattern();

  void fill(uint8_t hue, uint8_t sat, uint8_t val);
  void setPixelColor(uint8_t led, uint8_t hue, uint8_t sat, uint8_t val);
};

#endif // BACKLIGHTS_H
