#include "Backlights.h"
#include <math.h>

byte Backlights::lastPattern = Backlights::rainbow;

// The web UI limits the speed to 1-20 but MQTT can send anything, and 21 would make
// rainbow and aurora divide by zero
static uint8_t getSpeed() {
  return constrain(Backlights::getBreathPerMin().value, 1, 20);
}

void Backlights::begin() {
  pixels = new NeoPixelBus<NeoGrbFeature, Neo800KbpsMethod>(NUM_LEDS, BACKLIGHTS_PIN);
	pixels->Begin();
	pixels->Show();
}

void Backlights::loop() {
  uint8_t pattern = getLEDPattern();

  if (pattern != dark) {
    lastPattern = pattern;
  }

  if (off || pattern == dark) {
    fill(0, 0, 0);
  } else if (pattern == constant) {
    fill(getLEDHue(), getLEDSaturation(), getLEDValue());
  } else if (pattern == rainbow) {
    huesPattern(256 / NUM_LEDS / 2);  // Half the rainbow at once
  } else if (pattern == pulse) {
    pulsePattern();
  } else if (pattern == breath) {
    breathPattern();
  } else if (pattern == aurora) {
    huesPattern(getHuePerLed());
  } else {
    return;
  }
  pixels->Show();
}

void Backlights::pulsePattern() {
  float pulse_length_millis = (60.0f * 1000) / getSpeed();
  float valAdjust = 1 + abs(sin(2 * M_PI * millis() / pulse_length_millis)) * 254;
  uint16_t val = valAdjust * getLEDValue().value / 256;

  fill(getLEDHue(), getLEDSaturation(), val);
}

void Backlights::breathPattern() {
  // https://sean.voisen.org/blog/2011/10/breathing-led-with-arduino/
  // Avoid a 0 value as it shuts off the LEDs and we have to re-initialize.
  float pulse_length_millis = (60.0f * 1000) / getSpeed();
  float val = (exp(sin(2 * M_PI * millis() / pulse_length_millis)) - 0.36787944f) * 108.0f;
  val = val * getLEDValue().value / 256;

  fill(getLEDHue(), getLEDSaturation(), val);
}

// Goes through all the hues, each LED huePerLed ahead of the last
void Backlights::huesPattern(uint8_t huePerLed) {
  uint8_t hue = millis() / ((21 - getSpeed()) * 10) % 256;

  for (uint8_t led = 0; led < NUM_LEDS; led++) {
    setPixelColor(led, hue + led * huePerLed, getLEDSaturation(), getLEDValue());
  }
}

void Backlights::fill(uint8_t hue, uint8_t sat, uint8_t val) {
  for (uint8_t led = 0; led < NUM_LEDS; led++) {
    setPixelColor(led, hue, sat, val);
  }
}

void Backlights::setPixelColor(uint8_t led, uint8_t hue, uint8_t sat, uint8_t val) {
  RgbColor color = HsbColor(hue / 256.0, sat / 256.0, val / 256.0);
  pixels->SetPixelColor(led, colorGamma.Correct(color));
}
