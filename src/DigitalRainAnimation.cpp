#include "DigitalRainAnimation.h"
#include "ColorConversion.h"

// The size of a character
static const int lineWidth = 15;
static const int letterHeight = 16;

// The length of a drop, in characters
static const int minLength = 3;
static const int maxLength = 10;

static unsigned long getMsDelay() {
  // The web UI limits the speed to 1-50, but a speed of 0 would divide by zero
  uint8_t speed = DigitalRainAnimation::getMatrixSpeed();
  return 1000UL / (speed > 0 ? speed : 1);
}

// From ASCII codes 33 to 63 and 91 to 126, which are the ones MatrixCodeNFI has
static char randomChar() {
  return (char)(random(0, 2) == 0 ? random(33, 64) : random(91, 127));
}

static int randomLength() {
  return random(minLength, maxLength + 1);
}

DigitalRainAnimation::DigitalRainAnimation(TFT_eSPI *gfx) : _gfx(gfx) {
  _gfx->fillRect(0, 0, _gfx->width(), _gfx->height(), 0);
  numOfline = (_gfx->width() + lineWidth - 1) / lineWidth;
  numOfRows = (_gfx->height() + letterHeight - 1) / letterHeight + 2; // 2 greater than fits on the display

  line_length = std::vector<int8_t>(numOfline * 2);
  line_pos = std::vector<int8_t>(numOfline * 2);
  line_chars = std::vector<std::vector<char>>(numOfline);

  for (int line = 0; line < numOfline * 2; line += 2) {
    line_length[line] = randomLength();
    line_pos[line] = random(0, numOfRows + line_length[line]) - line_length[line];
    line_length[line + 1] = randomLength();
    line_pos[line + 1] = line_pos[line] - line_length[line] - random(minLength, maxLength);

    std::vector<char> &chars = line_chars[line / 2];
    chars = std::vector<char>(numOfRows);
    for (char &c : chars) {
      c = randomChar();
    }
  }
}

// Starts a drop again above the other one in its column, with a new length
void DigitalRainAnimation::lineUpdate(int dropIndex, int otherIndex) {
  line_length[dropIndex] = randomLength();
  int otherEnd = line_pos[otherIndex] - line_length[otherIndex];
  line_pos[dropIndex] = std::min(otherEnd - (int)random(minLength, maxLength), -1);
}

void DigitalRainAnimation::drawDrop(int startX, int lineNum, int dropIndex) {
  uint8_t hue = getMatrixHue();
  uint8_t val = getMatrixValue() * brightness / 255L;
  uint8_t sat = getMatrixSaturation();

  int first = line_pos[dropIndex];
  int last = first - line_length[dropIndex];
  for (int row = last; row <= first; row++) {
    int yPos = row * letterHeight;
    if (row >= 0 && yPos < _gfx->height()) { // On screen
      char &c = line_chars[lineNum][row];
      if (random(0, 10) == 0) {
        c = randomChar();
      }
      if (row == first) {
        _gfx->setTextColor(hsv2rgb565(hue, 60, val), 0);
      } else {
        _gfx->setTextColor(hsv2rgb565(hue, sat, map(row - last, 0, line_length[dropIndex], 10, val)), 0);
      }
      _gfx->setCursor(startX, yPos);
      _gfx->print(c);
    }
  }
}

void DigitalRainAnimation::lineAnimation(int lineNum) {
  int startX = lineNum * lineWidth;
  _gfx->fillRect(startX, 0, lineWidth, _gfx->height(), 0);

  int firstDrop = lineNum * 2;
  for (int drop : { firstDrop, firstDrop + 1 }) {
    drawDrop(startX, lineNum, drop);

    line_pos[drop]++;
    if (line_pos[drop] >= line_length[drop] + numOfRows) {
      lineUpdate(drop, drop ^ 1);
    }
  }
}

bool DigitalRainAnimation::loop() {
  uint32_t currentTime = millis();

  if (getMatrixHueCycling()) {
    // Fast cycling skips hues, as this isn't called often enough to show each one
    uint32_t cycleMs = max((int)getMatrixHueCycleTime(), 1) * 1000UL;
    uint32_t elapsed = currentTime - lastCycleTime;
    uint32_t hues = elapsed < cycleMs ? elapsed * 256 / cycleMs : 1;  // Longer if it wasn't showing
    if (hues > 0) {
      lastCycleTime = elapsed < cycleMs ? lastCycleTime + hues * cycleMs / 256 : currentTime;
      IntConfigItem& hue = getMatrixHue();
      hue = (hue + hues) % 256;
      // Each notify is sent to the web UI, which can't keep up with fast cycling
      if (currentTime - lastNotifyTime >= 1000) {
        lastNotifyTime = currentTime;
        hue.notify();
      }
    }
  }

  return currentTime - lastDrawTime >= getMsDelay();
}

void DigitalRainAnimation::animate(uint8_t brightness) {
  this->brightness = brightness;
  _gfx->setTextSize(1);

  for (int i = 0; i < numOfline; i++) {
    lineAnimation(i);
  }

  lastDrawTime = millis();
}
