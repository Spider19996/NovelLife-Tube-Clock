#include "TFTs.h"
#include "ColorConversion.h"
#include "IPSClock.h"
#include <WiFi.h>
#include "matrix-code-14.h"
#include <byteswap.h>

#define MATRIX_FONT &matrix_code_nfi14pt7b

#define DARKER_GREY 0x18E3

SemaphoreHandle_t TFTs::tftMutex = 0;
const char *TFTs::INVALID_DIGIT = "nosuchfile";

uint8_t StaticSprite::output_buffer[(TFT_HEIGHT * TFT_WIDTH + 1) * sizeof(uint16_t)];

// Draws one row of an image, blended with what's there already where alpha is less than 255
void StaticSprite::pushRowWithAlpha(int32_t x, int32_t y, int32_t w, const uint16_t *data, const uint8_t *alpha) {
  if (y < 0 || y >= _iheight) {
    return;
  }

  uint16_t *row = _img + y * _iwidth;
  for (int32_t i = std::max(0, -x); i < w && x + i < _iwidth; i++) {
    uint16_t &pixel = row[x + i];
    if (alpha[i] == 255) {
      pixel = __bswap_16(data[i]);
    } else if (alpha[i] != 0) {
      pixel = __bswap_16(fastBlend(alpha[i], data[i], __bswap_16(pixel)));
    }
  }
}

void StaticSprite::init() {

  _iwidth  = _dwidth  = _bitwidth = TFT_WIDTH;
  _iheight = _dheight = TFT_HEIGHT;

  cursor_x = 0;
  cursor_y = 0;
  setTextWrap(true, true);

  // Default scroll rectangle and gap fill colour
  _sx = 0;
  _sy = 0;
  _sw = TFT_WIDTH;
  _sh = TFT_HEIGHT;
  _scolor = TFT_BLACK;

  _img8   = output_buffer;
  _img8_1 = _img8;
  _img8_2 = _img8;
  _img    = (uint16_t*) _img8;
  _img4   = _img8;

  _created = true;

  rotation = 0;
  setViewport(0, 0, _dwidth, _dheight);
  setPivot(_iwidth/2, _iheight/2);
}

// Recursive, because code holding it calls things that claim it too, such as checkStatus()
void TFTs::claim() {
  xSemaphoreTakeRecursive(tftMutex, portMAX_DELAY);
}

void TFTs::release(){
  xSemaphoreGiveRecursive(tftMutex);
}

DigitalRainAnimation& TFTs::getMatrixAnimator() {
  static DigitalRainAnimation *animator = NULL;

  if (animator == NULL) {
    animator = new DigitalRainAnimation(&getSprite());
  }

  return *animator;
}

StaticSprite& TFTs::getSprite() {
  static bool initialized = false;
  static StaticSprite *sprite;

  if (!initialized) {
    initialized = true;
    sprite = new StaticSprite(tfts);
    sprite->init();
  }

  return *sprite;
}

static TFT_eSprite *statusSprite = NULL;

// The status sprite has four bits a pixel, so it's drawn in indexes into this
enum { STATUS_BLACK, STATUS_GOLD, STATUS_WHITE };
static const uint16_t statusPalette[16] = { TFT_BLACK, TFT_GOLD, TFT_WHITE };

// Its 1-5K are only allocated while a status is shown, see checkStatus()
TFT_eSprite& TFTs::getStatusSprite(int16_t height) {
  if (statusSprite == NULL) {
    statusSprite = new StaticSprite(tfts);
    statusSprite->setColorDepth(4);
  }

  if (statusSprite->created() && statusSprite->height() != height) {
    if (statusSprite->height() > height) {
      statusShrunk = true;
    }
    statusSprite->deleteSprite();
  }

  if (!statusSprite->created()) {
    statusSprite->createSprite(width(), height);	// If there isn't the memory, drawing on it does nothing
    statusSprite->createPalette(statusPalette);
  }

  statusSprite->fillSprite(STATUS_BLACK);
  return *statusSprite;
}

// Returns true if a status message was just removed, or replaced by a shorter one, so what it
// covered needs drawing again
bool TFTs::checkStatus() {
  bool uncovered = false;

  if (statusSet && millis() - statusTime > statusDuration) {
    claim();  // setStatus() is called by other tasks too
    if (millis() - statusTime > statusDuration) {
      statusSet = false;
      if (statusSprite != NULL) {
        statusSprite->deleteSprite();
      }
      uncovered = true;
    }
    release();
  }

  if (statusShrunk) {
    statusShrunk = false;
    uncovered = true;
  }

  if (uncovered) {
    invalidateAllDigits();
  }

  return uncovered;
}

void TFTs::setStatus(const char* s) {
  claim();

  statusCount = 0;
  TFT_eSprite& sprite = getStatusSprite(fontHeight(2));
  sprite.setTextDatum(BC_DATUM);
  sprite.setTextColor(STATUS_GOLD);
  sprite.drawString(s, width()/2, sprite.height(), 2);

  showStatus(5000);

  release();
}

// Copies the nth of value's lines. A value with line breaks is split at them, otherwise into lines
// of equal length.
static void statusLine(const char *value, uint8_t lines, uint8_t n, char (&line)[64]) {
  const char *start = value;
  const char *end;

  if (strchr(value, '\n') != NULL) {
    for (uint8_t i = 0; i < n && *start; i++) {
      start = strchr(start, '\n');
      start = start != NULL ? start + 1 : value + strlen(value);
    }
    for (end = start; *end && *end != '\n'; end++);
  } else {
    size_t length = strlen(value);
    size_t perLine = (length + lines - 1) / lines;
    start += std::min(length, n * perLine);
    end = start + std::min(perLine, strlen(start));
  }

  size_t count = std::min((size_t)(end - start), sizeof(line) - 1);
  memcpy(line, start, count);
  line[count] = 0;
}

// The width of the widest of value's lines in font
static int16_t widestLine(TFT_eSPI& tft, const char *value, uint8_t lines, uint8_t font) {
  char line[64];
  int16_t widest = 0;

  for (uint8_t n = 0; n < lines; n++) {
    statusLine(value, lines, n, line);
    widest = std::max(widest, tft.textWidth(line, font));
  }

  return widest;
}

// The font and number of lines that a status with a label shows value in
static void labelledLayout(TFT_eSPI& tft, const char *value, bool split, uint8_t& font, uint8_t& lines) {
  font = 2;
  lines = 1;

  if (strchr(value, '\n') != NULL) {
    // Its lines as they are, in the bigger font if they fit
    lines = 1 + std::count(value, value + strlen(value), '\n');
    font = widestLine(tft, value, lines, 4) <= tft.width() - 4 ? 4 : 2;
  } else {
    // The biggest font and fewest lines it fits in. If it doesn't fit, the ends are cut off.
    static const struct { uint8_t font, lines; } layouts[] = { {4, 1}, {4, 2}, {2, 1}, {2, 2}, {2, 3}, {2, 4} };
    for (auto& layout : layouts) {
      if (layout.lines > 1 && !split) {
        continue;
      }

      font = layout.font;
      lines = layout.lines;
      if (widestLine(tft, value, lines, font) <= tft.width() - 4) {
        break;
      }
    }
  }
}

// The height of a status with a label
static int16_t labelledHeight(TFT_eSPI& tft, const char *value, bool split) {
  uint8_t font, lines;
  labelledLayout(tft, value, split, font, lines);

  // At least two lines of font 4, so that changing to a value in fewer lines doesn't redraw the digits
  int16_t valueHeight = std::max(tft.fontHeight(font) * lines, tft.fontHeight(4) * 2);
  return tft.fontHeight(2) + valueHeight;
}

// Draws label at the top of sprite, and value in the middle of the space below it
static void drawLabelled(TFT_eSPI& tft, TFT_eSprite& sprite, const char *label, const char *value, bool split) {
  uint8_t font, lines;
  char line[64];
  labelledLayout(tft, value, split, font, lines);

  int16_t labelHeight = tft.fontHeight(2);
  int16_t lineHeight = tft.fontHeight(font);

  sprite.setTextDatum(TC_DATUM);
  sprite.setTextColor(STATUS_GOLD);
  sprite.drawString(label, tft.width()/2, 0, 2);

  sprite.setTextColor(STATUS_WHITE);
  int16_t y = labelHeight + (sprite.height() - labelHeight - lineHeight * lines) / 2;
  for (uint8_t n = 0; n < lines; n++, y += lineHeight) {
    statusLine(value, lines, n, line);
    sprite.drawString(line, tft.width()/2, y, font);
  }
}

// The displays in order from the left
static const uint8_t displaysFromLeft[NUM_DIGITS] =
  { HOURS_TENS, HOURS_ONES, MINUTES_TENS, MINUTES_ONES, SECONDS_TENS, SECONDS_ONES };

void TFTs::setStatus(const DisplayStatus *statuses, uint8_t count) {
  count = std::min(count, (uint8_t)NUM_DIGITS);
  if (count == 0) {
    return;
  }

  claim();

  // Displays that had a status and won't now need their digits drawing again
  if (statusSet && (statusCount == 0 || count < statusCount)) {
    statusShrunk = true;
  }

  // One sprite, drawn for each display in turn, as each takes up to 5K. All are as high as the highest.
  int16_t height = 0;
  for (uint8_t n = 0; n < count; n++) {
    strlcpy(statusTexts[n].label, statuses[n].label, sizeof(statusTexts[n].label));
    strlcpy(statusTexts[n].value, statuses[n].value, sizeof(statusTexts[n].value));
    statusTexts[n].split = statuses[n].split;
    height = std::max(height, labelledHeight(*this, statusTexts[n].value, statusTexts[n].split));
  }
  statusCount = count;
  getStatusSprite(height);

  showStatus(6000);  // Longer, as there's more to read

  release();
}

// Shows the status for duration milliseconds
void TFTs::showStatus(unsigned long duration) {
  statusTime = millis();
  statusDuration = duration;
  statusSet = true;

  uint8_t saved = chip_select.getDigitMap();
  drawStatusEverywhere();
  chip_select.setDigitMap(saved, true);
}

// Draws the status on digit's display, which is selected. One status on every display can be drawn on
// several at once.
void TFTs::drawStatus(uint8_t digit) {
  if (!enabled) {
    return;
  }

  if (statusSet && statusSprite != NULL) {
    if (statusCount > 0) {
      uint8_t n = 0;
      while (n < statusCount && displaysFromLeft[n] != digit) {
        n++;
      }
      if (n == statusCount) {
        return;  // It has none
      }

      statusSprite->fillSprite(STATUS_BLACK);
      drawLabelled(*this, *statusSprite, statusTexts[n].label, statusTexts[n].value, statusTexts[n].split);
    }

    statusSprite->pushSprite(0, height() - statusSprite->height());
  }
}

// Draws the status on every display it's on. Changes which displays are selected.
void TFTs::drawStatusEverywhere() {
  if (statusCount == 0) {
    chip_select.setAll();
    drawStatus(HOURS_TENS);  // The same on all of them
  } else {
    for (uint8_t n = 0; n < statusCount; n++) {
      chip_select.setDigit(displaysFromLeft[n]);
      drawStatus(displaysFromLeft[n]);
    }
  }
}

void TFTs::animateRain() {
  DigitalRainAnimation& animator = getMatrixAnimator();

  if (animator.loop()) {
    claim();

    uint8_t saved = chip_select.getDigitMap();
    chip_select.setAll();

    TFT_eSprite& sprite = getSprite();
    sprite.setFreeFont(MATRIX_FONT);                   // Select the font
    animator.animate(dimming);
    pushAroundStatus(sprite);
    drawStatusEverywhere();

    chip_select.setDigitMap(saved, true);

    release();
  }
}

// Pushes a frame of an animation to the selected displays, except where a status is on those that show one.
// A frame there would cover the status until it's drawn again, which flickers, and with the rain more so on
// the displays it's drawn on last.
void TFTs::pushAroundStatus(TFT_eSprite &sprite) {
  if (!statusSet || statusSprite == NULL || !statusSprite->created()) {
    sprite.pushSprite(0, 0);
    return;
  }

  int16_t statusTop = height() - statusSprite->height();
  sprite.pushSprite(0, 0, 0, 0, width(), statusTop);

  // The rest of the frame goes on the displays without a status
  uint8_t all = chip_select.getDigitMap();
  uint8_t without = 0;
  if (statusCount > 0) {
    without = all;
    for (uint8_t n = 0; n < statusCount; n++) {
      without &= ~(1 << displaysFromLeft[n]);
    }
  }

  if (without != 0) {
    chip_select.setDigitMap(without);
    sprite.pushSprite(0, statusTop, 0, statusTop, width(), height() - statusTop);
    chip_select.setDigitMap(all);
  }
}

void TFTs::drawMeter(int val, bool first, const char *legend) {
  if (!enabled) {
    return;
  }

  static uint16_t last_angle = 30;

  int x = width() / 2;
  int y = height() / 2;
  int r = width() / 2;

  claim();
  uint8_t saved = chip_select.getDigitMap();

  chip_select.setAll();

  if (first) {
    last_angle = 30;
    fillCircle(x, y, r, DARKER_GREY);
    drawSmoothCircle(x, y, r, TFT_SILVER, DARKER_GREY);
    uint16_t tmp = r - 3;
    drawArc(x, y, tmp, tmp - tmp / 5, last_angle, 330, TFT_BLACK, DARKER_GREY);
  }

  r -= 3;

  // Range here is 0-100 so value is scaled to an angle 30-330
  int val_angle = map(val, 0, 100, 30, 330);


  if (last_angle != val_angle) {
    char str_buf[8];         // Buffed for string
    itoa (val, str_buf, 10); // Convert value to string (null terminated)

    setTextDatum(MC_DATUM);
    setTextColor(TFT_WHITE, DARKER_GREY, true);
    setTextFont(4);
    drawString(str_buf, x, y);

    setTextDatum(TC_DATUM);
    setTextColor(TFT_GOLD, DARKER_GREY, true);
    setTextFont(2);
    drawString(legend, x, y + (r * 0.4));

    setTextColor(defaultTextColor, defaultTextBackground, true);

    // Allocate a value to the arc thickness dependant of radius
    uint8_t thickness = r / 5;
    if ( r < 25 ) thickness = r / 3;

    // Update the arc, only the zone between last_angle and new val_angle is updated
    if (val_angle > last_angle) {
      drawArc(x, y, r, r - thickness, last_angle, val_angle, TFT_SKYBLUE, TFT_BLACK); // TFT_SKYBLUE random(0x10000)
    }
    else {
      drawArc(x, y, r, r - thickness, val_angle, last_angle, TFT_BLACK, DARKER_GREY);
    }
    last_angle = val_angle; // Store meter arc position for next redraw
  }

  chip_select.setDigitMap(saved, true);

  release();
}

void TFTs::setShowDigits(byte show) {
  showDigits = show;
}

void TFTs::setDimming(uint8_t dimming) {
  if (dimming != this->dimming) {
    invalidateAllDigits();
    this->dimming = dimming;
  }
}

void TFTs::reserveDigit(int digit) {
  if (digit != reservedDigit) {
    if (reservedDigit >= 0) {
      setDigit(reservedDigit, INVALID_DIGIT, false);  // So it's drawn again
    }
    reservedDigit = digit;
  }
}

void TFTs::invalidateAllDigits() {
  for (uint8_t digit=0; digit < NUM_DIGITS; digit++) {
    setDigit(digit, INVALID_DIGIT, false);
  }
}

void TFTs::begin(fs::FS& fs) {
  if (tftMutex == 0) {
    tftMutex = xSemaphoreCreateRecursiveMutex();
  }

  this->fs = &fs;
  
  // Start with all displays selected.
  chip_select.begin();
  chip_select.setAll();
  writecommand(1);

  // Initialize the super class.
  init();

  
  // Clear all displays
  fillScreen(TFT_BLACK);

  invalidateAllDigits();

  // Turn power on to displays.
  pinMode(TFT_BACKLIGHT_PIN, OUTPUT);

  enableAllDisplays();
}

void TFTs::enableAllDisplays() {
  chip_select.setAll();
  writecommand(0x29); // Display ON
  digitalWrite(TFT_BACKLIGHT_PIN, TFT_BACKLIGHT_ON_VALUE);
  enabled = true;
}

void TFTs::disableAllDisplays() {
  chip_select.setAll();
  writecommand(0x28); // Display OFF
  digitalWrite(TFT_BACKLIGHT_PIN, TFT_BACKLIGHT_OFF_VALUE);
  enabled = false;
}

void TFTs::clear() {
  // Start with all displays selected.
  chip_select.setAll();
  enableAllDisplays();
}

void TFTs::setDigit(uint8_t digit, const char *name, bool show) {
  bool changed = strcmp(icons[digit], name) != 0;
  strcpy(icons[digit], name);
  
  if (show && changed && digit != reservedDigit) {
    showDigit(digit);
  }
}

/* 
 * Displays the bitmap for the value to the given digit. 
 */
void TFTs::showDigit(uint8_t digit) {
  if (!enabled) {
    return;
  }

  if (*icons[digit] == 0) {
    chip_select.setDigit(digit);
    fillScreen(TFT_BLACK);
    drawStatus(digit);
  } else {
    TFT_eSprite& sprite = drawImage(digit);
    sprite.pushSprite(0,0);
    drawStatus(digit);
  }
}

uint8_t calc_shift(uint16_t mask) {
    uint8_t count = 0;
    if ((mask & 0xFFFF) == 0) {
        count += 16;
        mask >>= 16;
    }
    if ((mask & 0xFF) == 0) {
        count += 8;
        mask >>= 8;
    }
    if ((mask & 0xF) == 0) {
        count += 4;
        mask >>= 4;
    }
    if ((mask & 0x3) == 0) {
        count += 2;
        mask >>= 2;
    }
    if ((mask & 0x1) == 0) {
        count += 1;
    }
    return count;
}

uint16_t rotate_right(uint16_t value, int count) {
  return (value >> count) | (value << (16 - count));
}

// These BMP functions are stolen directly from the TFT_SPIFFS_BMP example in the TFT_eSPI library.
// Unfortunately, they aren't part of the library itself, so I had to copy them.
// I've modified DrawImage to buffer the whole image at once instead of doing it line-by-line.
bool TFTs::LoadBMPImageIntoBuffer(fs::File &bmpFile) {
  uint32_t bmpStart, headerSize, paletteSize = 0;
  int16_t w, h;
  uint16_t bitDepth;
  
  // First two bytes should already have been read
  bmpFile.seek(8, fs::SeekCur); // Skip file size and a reserved word
  bmpStart = read32(bmpFile); // start of bitmap
  headerSize = read32(bmpFile); // header size
  int32_t bmpWidth = read32(bmpFile); // width
  int32_t bmpHeight = read32(bmpFile); // height, negative if the rows are top down

  // Images come from uploaded archives so don't trust the header. Anything bigger than
  // the display would overflow the row buffers in LoadImageBytesIntoSprite().
  if (bmpWidth <= 0 || bmpWidth > TFT_WIDTH || bmpHeight == 0 || abs(bmpHeight) > TFT_HEIGHT) {
    return false;
  }
  w = bmpWidth;
  h = bmpHeight;
  uint16_t planes = read16(bmpFile); // color planes (must be 1)
  if (planes != 1) {
    return false;
  }

  bitDepth = read16(bmpFile);
  if (bitDepth != 24 && bitDepth != 16 && bitDepth != 1 && bitDepth != 4 && bitDepth != 2 && bitDepth != 8) {
    return false;
  }

  int32_t compression = read32(bmpFile);

  uint32_t *palette = NULL;
  MaskData maskData;
  if (bitDepth <= 8) // 1,2,4,8 bit bitmap: read color palette
  {
    read32(bmpFile); read32(bmpFile); read32(bmpFile); // size, w resolution, h resolution
    paletteSize = read32(bmpFile);
    if (paletteSize == 0) paletteSize = 1 << bitDepth; // if 0, size is 2^bitDepth
    if (paletteSize > (1u << bitDepth)) {
      return false;   // A pixel can't index more colors than this
    }

    // On the heap because the clock task doesn't have 1K of stack to spare. Room for every
    // color a pixel can index, even if the palette is shorter.
    palette = (uint32_t*)calloc(1 << bitDepth, sizeof(uint32_t));
    if (palette == NULL) {
      return false;
    }

    if (compression == 3) {
      bmpFile.seek(14 + 12 + headerSize); // start of color palette
    } else if (compression == 6) {
      bmpFile.seek(14 + 16 + headerSize); // start of color palette
    } else {
      bmpFile.seek(14 + headerSize); // start of color palette
    }
    for (uint16_t i = 0; i < paletteSize; i++) {
      palette[i] = read32(bmpFile);
    }
  } else if (bitDepth == 16) {
    // Seek past some data
    bmpFile.seek(20, fs::SeekCur);
    if (bmpFile.position() != bmpStart) {
      maskData.rMask = read32(bmpFile);
      maskData.rShift = (calc_shift(maskData.rMask) - (5 - __builtin_popcount(maskData.rMask))) % 16;
      maskData.gMask = read32(bmpFile);
      maskData.gShift = (calc_shift(maskData.gMask) - (6 - __builtin_popcount(maskData.gMask))) % 16;
      maskData.bMask = read32(bmpFile);
      maskData.bShift = (calc_shift(maskData.bMask) - (5 - __builtin_popcount(maskData.bMask))) % 16;
      if (maskData.gMask != 0x07e0) {  // 0x07e0 is the green mask for RGB565
        // We have either ARGB4444 or ARGB1555
        maskData.aMask = read32(bmpFile);
        maskData.aShift = calc_shift(maskData.aMask);
      }
    }
  }

  bmpFile.seek(bmpStart);

  bool loaded = LoadImageBytesIntoSprite(w, abs(h), bitDepth, ((bitDepth * w +31) >> 5) * 4, h > 0, &maskData, palette, bmpFile);
  free(palette);

  return loaded;
}

bool TFTs::LoadCLKImageIntoBuffer(fs::File &clkFile) {
  int16_t w, h;

  // First two bytes should already have been read
  w = read16(clkFile);
  h = read16(clkFile);

  // Don't trust the header, see LoadBMPImageIntoBuffer()
  if (w <= 0 || w > TFT_WIDTH || h <= 0 || h > TFT_HEIGHT) {
    return false;
  }

  MaskData maskData;

  return LoadImageBytesIntoSprite(w, h, 16, w * 2, false, &maskData, 0, clkFile);
}

uint16_t TFTs::dimColor(uint16_t color) {
  if (dimming == 255) {
    return color;
  }

  // 16 BPP pixel format: R5, G6, B5 ; bin: RRRR RGGG GGGB BBBB
  // align to 8-bit value (MSB left aligned)
  uint16_t r, g, b;

  r = color >> 11;
  g = (color >> 5) & 0x3f;
  b = color & 0x1f;

  r *= dimming;
  g *= dimming;
  b *= dimming;
  r = r >> 8;
  g = g >> 8;
  b = b >> 8;

  return (r << 11) | (g << 5) | b;
}

void TFTs::setMonochromeColor(int color) {
  monochromeColor = color;
}

// No colors for the face as it is
void TFTs::startTint(const uint16_t *colors) {
  bool changed = colors != 0 && memcmp(tints, colors, sizeof(tints)) != 0;
  if (changed) {
    memcpy(tints, colors, sizeof(tints));
  }
  setTintMode(colors != 0 ? TINTS : NO_TINT, changed);
}

void TFTs::startRandomTint() {
  setTintMode(RANDOM_TINT, false);
}

void TFTs::setTintMode(tint_t mode, bool changed) {
  changed = changed || mode != tintMode;
  tintMode = mode;
  tinting = mode != NO_TINT;
  if (changed) {
    invalidateAllDigits();
  }
}

bool TFTs::LoadImageBytesIntoSprite(int16_t w, int16_t h, uint8_t bitDepth, int16_t rowSize, bool reversed, MaskData *pMaskData, uint32_t *palette, fs::File &file) {
  int16_t x = (TFT_WIDTH - w) / 2;
  int16_t y = (imageRows - h) / 2;

  uint32_t outputBufferSize = w * 2;
  if (outputBufferSize < rowSize) {
    outputBufferSize = rowSize; // So that input and output buffer can be the same. Basically for bitDepth >= 16
  }
  uint8_t outputBuffer[outputBufferSize];
  uint8_t alphaBuffer[w];

  uint32_t inputBufferSize = rowSize;
  uint8_t *inputBuffer = outputBuffer;

  if (bitDepth < 16) {
    inputBuffer = (uint8_t*)malloc(inputBufferSize);
    if (inputBuffer == NULL) {
      return false;
    }
  }

  uint8_t opaque = rotate_right(pMaskData->aMask, pMaskData->aShift);
  if (bitDepth == 1 && monochromeColor >= 0) {
    opaque = 1;
  }
  StaticSprite& sprite = getSprite();
  bool leaveBackground = opaque != 0;
  leaveBackground = leaveBackground || (w == TFT_WIDTH && h == TFT_HEIGHT);
  if (!leaveBackground) {
    sprite.fillSprite(0);
  }
  
  bool oldSwapBytes = sprite.getSwapBytes();
  sprite.setSwapBytes(true);

  // 0,0 coordinates are top left
  // dimColor() takes a uint16_t, so keep -1 meaning 'use the palette'
  int oneBitColor = monochromeColor >= 0 ? dimColor(monochromeColor) : -1;

  for (int row = 0; row < h; row++) {
    size_t read = file.read(inputBuffer, inputBufferSize);
    if (read != inputBufferSize) {
      break;
    }
    
    // Colors are already in 16-bit R5, G6, B5 format
    if (
      dimming != 255
      || bitDepth != 16
      || tint >= 0
      || pMaskData->aMask != 0
    ) {
      uint8_t*  inputPtr = inputBuffer;

      for (int col = 0; col < w; col++)
      {
        uint16_t r, g, b;
        uint32_t c = 0;
        int pixel = 0;

        switch (bitDepth) {
          case 24:
            b = *inputPtr++;
            g = *inputPtr++;
            r = *inputPtr++;
            break;
          case 16:
            {
              uint16_t pix;
              ((uint8_t *)&pix)[0] = inputBuffer[col*2]; // LSB
              ((uint8_t *)&pix)[1] = inputBuffer[col*2+1]; // MSB

              // align to 8-bit value (MSB left aligned)
              r = rotate_right((pix & pMaskData->rMask), pMaskData->rShift);
              g = rotate_right((pix & pMaskData->gMask), pMaskData->gShift);
              b = rotate_right((pix & pMaskData->bMask), pMaskData->bShift);
              if (opaque != 0) {
                alphaBuffer[col] = rotate_right((pix & pMaskData->aMask), pMaskData->aShift) * 255 / opaque;
              }
            }
            break;
          case 8:
            c = palette[*inputPtr++];
            b = (c >> 3) & 0x1f; g = (c >> 10) & 0x3f; r = (c >> 19) & 0x1f;
            break;
          case 4:
            c = palette[(*inputPtr >> ((col & 0x01)?0:4)) & 0x0F];
            if (col & 0x01) inputPtr++;
            b = (c >> 3) & 0x1f; g = (c >> 10) & 0x3f; r = (c >> 19) & 0x1f;
            break;
          case 2:
            pixel = (*inputPtr >> ((3 - (col & 0x03))<< 1)) & 0x03;
            if ((col & 0x03) == 0x03) inputPtr++;
            c = palette[pixel];
            b = (c >> 3) & 0x1f; g = (c >> 10) & 0x3f; r = (c >> 19) & 0x1f;
            break;
          case 1:
            pixel = (*inputPtr >> (7 - (col & 0x07))) & 0x01;
            if ((col & 0x07) == 0x07) inputPtr++;
            alphaBuffer[col] = 255;
            if (oneBitColor >= 0 && pixel == 1) {
              r = (oneBitColor >> 11) & 0x1f;
              b = (oneBitColor) & 0x1f;
              g = (oneBitColor >> 5) & 0x3f;
            } else {
              c = palette[pixel];
              b = (c >> 3) & 0x1f; g = (c >> 10) & 0x3f; r = (c >> 19) & 0x1f;
              if (b == 0 && g == 0 && r == 0) {
                alphaBuffer[col] = 0;
              }
            }
            break;
        }
        if (tint >= 0) {
          // Its brightest part, 0 to 63, so shades and soft edges stay. How bright it looks would make red
          // and blue faces dark.
          uint32_t grey = std::max(g, (uint16_t)(std::max(r, b) * 63 / 31));
          r = grey * (tint >> 11) / 63;
          g = grey * ((tint >> 5) & 0x3f) / 63;
          b = grey * (tint & 0x1f) / 63;
        }
        if (dimming != 255 && bitDepth != 1) {
          r *= dimming;
          g *= dimming;
          b *= dimming;
          r = r >> 8;
          g = g >> 8;
          b = b >> 8;
        }
        // convert to RGB565
        uint16_t finalPixel = (r << 11) | (g << 5) | b;
        outputBuffer[col*2+1] = finalPixel >> 8;
        outputBuffer[col*2] = finalPixel & 0xff;
      }
    }

    int spriteRow = reversed ? (h-row-1) + y : row + y;
    if (opaque != 0) {
      sprite.pushRowWithAlpha(x, spriteRow, w, (uint16_t*)outputBuffer, alphaBuffer);
    } else {
      sprite.pushImage(x, spriteRow, w, 1, (uint16_t*)outputBuffer);
    }
  }


  sprite.setSwapBytes(oldSwapBytes);

  if (bitDepth < 16) {
    free(inputBuffer);
  }

  return true;
}

bool TFTs::LoadImageIntoBuffer(const char* filename) {
  bool loaded = false;

  // No exists() check first, it opens the file too
  fs::File file = fs->open(filename, "r");
  if (file) {
    // The C library would read it through a 4 KB buffer, for every digit that changes. Its rows are a few
    // hundred bytes, and LittleFS has its own 512 byte cache.
    file.setBufferSize(512);
    uint16_t magic = read16(file);

    if (magic == 0x4B43) { // look for "CK" header
      loaded = LoadCLKImageIntoBuffer(file);
    }

    if (magic == 0x4D42) {
      loaded = LoadBMPImageIntoBuffer(file);
    }

    file.close();
  }

  if (!loaded) {
    getSprite().fillSprite(0);
  }
  return loaded;
}

TFT_eSprite& TFTs::drawImage(uint8_t digit) {
  char filename[255];

  yield();

  chip_select.setDigit(digit);

  if (showDigits == IPSClock::WEATHER) {
    strcpy(filename, "/ips/weather_cache/");
  } else {
    strcpy(filename, "/ips/cache/");
  }
  strcat(filename, icons[digit]);
  strcat(filename, ".bmp");
  
  if (tinting) {
    if (tintMode == RANDOM_TINT) {
      // Far enough from its last color to look like another one
      static uint8_t hues[NUM_DIGITS];
      hues[digit] += random(40, 217);
      tints[digit] = hsv2rgb565(hues[digit], 255, 255);
    }
    tint = tints[digit];
  }
  LoadImageIntoBuffer(filename);
  tint = -1;

  return getSprite();
}


// These read 16- and 32-bit types from the SD card file.
// BMP data is stored little-endian, Arduino is little-endian too.
// May need to reverse subscript order if porting elsewhere.

uint16_t TFTs::read16(fs::File &f) {
  uint16_t result;
  ((uint8_t *)&result)[0] = f.read(); // LSB
  ((uint8_t *)&result)[1] = f.read(); // MSB
  return result;
}

uint32_t TFTs::read32(fs::File &f) {
  uint32_t result;
  ((uint8_t *)&result)[0] = f.read(); // LSB
  ((uint8_t *)&result)[1] = f.read();
  ((uint8_t *)&result)[2] = f.read();
  ((uint8_t *)&result)[3] = f.read(); // MSB
  return result;
}
//// END STOLEN CODE
