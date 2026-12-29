#ifndef _DIGITAL_RAIN_ANIMATION_H
#define _DIGITAL_RAIN_ANIMATION_H
#include <vector>
#include <ConfigItem.h>
#include <TFT_eSPI.h>

class DigitalRainAnimation {
public:
  DigitalRainAnimation(TFT_eSPI *gfx);

  static ByteConfigItem& getMatrixSpeed() { static ByteConfigItem matrix_speed("matrix_speed", 16); return matrix_speed; }
  static IntConfigItem& getMatrixHueCycleTime() { static IntConfigItem matrix_hue_cycle_time("matrix_hue_cycle_time", 139); return matrix_hue_cycle_time; }
  static BooleanConfigItem& getMatrixHueCycling() { static BooleanConfigItem matrix_hue_cycling("matrix_hue_cycling", false); return matrix_hue_cycling; }
  static IntConfigItem& getMatrixHue() { static IntConfigItem matrix_hue("matrix_hue", 85); return matrix_hue; }
  static ByteConfigItem& getMatrixSaturation() { static ByteConfigItem matrix_saturation("matrix_saturation", 255); return matrix_saturation; }
  static ByteConfigItem& getMatrixValue() { static ByteConfigItem matrix_value("matrix_value", 255); return matrix_value; }

  // Moves the hue on if it cycles. Returns true if it's time for the next frame.
  bool loop();
  // Draws the next frame
  void animate(uint8_t brightness);

private:
  TFT_eSPI *_gfx;
  int numOfline;                    // Columns of characters
  int numOfRows;
  uint8_t brightness = 255;
  uint32_t lastDrawTime = 0;
  uint32_t lastCycleTime = 0;
  uint32_t lastNotifyTime = 0;      // Last time a hue change was sent to the web UI
  // There are two drops in each column
  std::vector<int8_t> line_length;
  std::vector<int8_t> line_pos;     // The row of the drop's first character
  std::vector<std::vector<char>> line_chars;

  void lineUpdate(int dropIndex, int otherIndex);
  void drawDrop(int startX, int lineNum, int dropIndex);
  void lineAnimation(int lineNum);
};

#endif
