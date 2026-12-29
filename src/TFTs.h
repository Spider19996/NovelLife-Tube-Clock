#ifndef TFTS_H
#define TFTS_H

#include <FS.h>
#include <TFT_eSPI.h>
#include "ChipSelect.h"
#include "DigitalRainAnimation.h"

class StaticSprite : public TFT_eSprite {
public:
  StaticSprite(TFT_eSPI *tft) : TFT_eSprite(tft) {}
  void pushRowWithAlpha(int32_t x, int32_t y, int32_t w, const uint16_t *data, const uint8_t *alpha);
  void init();

  static uint8_t output_buffer[(TFT_HEIGHT * TFT_WIDTH + 1) * sizeof(uint16_t)];
};

struct MaskData {
  uint16_t rMask = 0xf800;
  uint16_t gMask = 0x07e0;
  uint16_t bMask = 0x001f;
  uint16_t aMask = 0;
  uint8_t rShift = 11;
  uint8_t gShift = 5;
  uint8_t bShift = 0;
  uint8_t aShift = 0;
};

class TFTs : public TFT_eSPI {
public:
  TFTs() : TFT_eSPI(), chip_select(), enabled(false)
    {}

  static const char* INVALID_DIGIT;

  void claim();
  void release();

  void begin(fs::FS& fs);
  void clear();
  void setShowDigits(byte);

  // Which image a digit shows. It's only drawn if that's a different one.
  void setDigit(uint8_t digit, const char* name, bool show=true);

  // Keeps setDigit() from drawing on a display that something else uses, or -1 for none
  void reserveDigit(int digit);

  void invalidateAllDigits();

  void showDigit(uint8_t digit);
  TFT_eSprite& drawImage(uint8_t digit);
  StaticSprite& getSprite();

  void animateRain();
  void pushAroundStatus(TFT_eSprite &sprite);

  // Images are drawn in the middle of this many rows from the top of the display
  void setImageRows(uint16_t rows) { imageRows = rows; }
  // Controls the power to all displays
  void enableAllDisplays();
  void disableAllDisplays();
  bool isEnabled()                   { return enabled; }
  void setDimming(uint8_t dimming);

  // Making chip_select public so we don't have to proxy all methods, and the caller can just use it directly.
  ChipSelect chip_select;

  void setStatus(const char*);
  void setStatus(const String& s) { setStatus(s.c_str()); }
  // A small label above a value in bigger text. The value can have line breaks, or if split, a value
  // too long for one line can go on more. There's a different one on each of the first count displays from
  // the left, so all of them can be read at once. The displays after them show as they are.
  struct DisplayStatus { const char *label; const char *value; bool split; };
  void setStatus(const DisplayStatus *statuses, uint8_t count);
  bool checkStatus();
  bool hasStatus() { return statusSet; }  // Until checkStatus() finds it has run out
  void drawMeter(int val, bool first, const char *legend);

  uint16_t dimColor(uint16_t pixel);
  void setMonochromeColor(int color);

  // The colors of the clock face's digits, one for each. They're drawn again if the colors have changed.
  // Used until stopTint(), so not for the weather, which draws one of the face's images too.
  void startTint(const uint16_t *colors);
  void startRandomTint();   // A new color for each digit whenever it's drawn, so when it changes
  void stopTint() { tinting = false; }

private:
  static SemaphoreHandle_t tftMutex;

  TFT_eSprite& getStatusSprite(int16_t height);
  void showStatus(unsigned long duration);
  DigitalRainAnimation& getMatrixAnimator();
  void drawStatus(uint8_t digit);
  void drawStatusEverywhere();

  byte showDigits = 0;
  uint16_t imageRows = TFT_HEIGHT;
  uint8_t dimming = 255; // amount of dimming graphics
  int monochromeColor = -1;
  uint16_t tints[NUM_DIGITS] = {};  // White leaves a white face as it is
  enum tint_t : uint8_t { NO_TINT, TINTS, RANDOM_TINT };
  void setTintMode(tint_t mode, bool changed);
  tint_t tintMode = NO_TINT;    // How the digits were last drawn
  bool tinting = false;
  int tint = -1;          // Of the image being drawn, -1 for none

  unsigned long statusTime = 0;
  unsigned long statusDuration = 5000;
  bool statusSet = false;
  bool statusShrunk = false;
  // Copies of the statuses from setStatus(statuses, count), 0 of them when one status is on every display
  struct StatusText { char label[24]; char value[64]; bool split; };
  StatusText statusTexts[NUM_DIGITS];
  uint8_t statusCount = 0;

  uint16_t defaultTextColor = TFT_WHITE;
  uint16_t defaultTextBackground = TFT_BLACK;
  char icons[NUM_DIGITS][16];
  int reservedDigit = -1;

  bool enabled;
  fs::FS* fs;

  bool LoadImageIntoBuffer(const char* filename);
  bool LoadBMPImageIntoBuffer(fs::File &file);
  bool LoadCLKImageIntoBuffer(fs::File &file);
  bool LoadImageBytesIntoSprite(int16_t w, int16_t h, uint8_t bpp, int16_t rowSize, bool reversed, MaskData *pMaskData, uint32_t *palette, fs::File &file);

  uint16_t read16(fs::File &f);
  uint32_t read32(fs::File &f);
};

extern TFTs *tfts;


#endif // TFTS_H
