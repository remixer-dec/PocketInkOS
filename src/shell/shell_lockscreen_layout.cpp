#include "shell/shell_lockscreen_layout.h"

#include "sys/global.h"
#include "sys/services/lockscreen_content.h"
#include "sys/system_config.h"
#include "ui/icon_ascii_font.h"

#include <ctype.h>
#include <cstring>

namespace {

LockscreenLayoutConfig lockscreenConfig;

constexpr int16_t kClockY = 104;
constexpr uint8_t kClockTextSize = 4;
constexpr uint8_t kPeriodTextSize = 2;
constexpr int16_t kPeriodGap = 4;

bool asciiEqualIgnoreCase(const char *a, const char *b) {
  if (a == nullptr || b == nullptr) {
    return false;
  }
  while (*a != '\0' && *b != '\0') {
    const char ca = static_cast<char>(tolower(static_cast<unsigned char>(*a)));
    const char cb = static_cast<char>(tolower(static_cast<unsigned char>(*b)));
    if (ca != cb) {
      return false;
    }
    a++;
    b++;
  }
  return *a == '\0' && *b == '\0';
}

bool parseBoolValue(const char *value, bool fallback) {
  if (asciiEqualIgnoreCase(value, "1") || asciiEqualIgnoreCase(value, "true") ||
      asciiEqualIgnoreCase(value, "yes") || asciiEqualIgnoreCase(value, "on")) {
    return true;
  }
  if (asciiEqualIgnoreCase(value, "0") ||
      asciiEqualIgnoreCase(value, "false") ||
      asciiEqualIgnoreCase(value, "no") || asciiEqualIgnoreCase(value, "off")) {
    return false;
  }
  return fallback;
}

void drawCenteredText(AppDisplay &display, const char *text, int16_t y) {
  int16_t textX;
  int16_t textY;
  uint16_t textW;
  uint16_t textH;
  display.getTextBounds(text, 0, y, &textX, &textY, &textW, &textH);
  display.setCursor((EPD_WIDTH - textW) / 2 - textX, y);
  display.print(text);
}

void drawCenteredIcon(AppDisplay &display, char icon, int16_t y,
                      uint8_t textSize = 1) {
  const char text[2] = {icon, '\0'};
  display.setFont(&iconASCII12pt7b);
  display.setTextSize(textSize);
  display.setTextColor(1);
  int16_t iconX;
  int16_t iconY;
  uint16_t iconW;
  uint16_t iconH;
  display.getTextBounds(text, 0, 0, &iconX, &iconY, &iconW, &iconH);
  display.setCursor((EPD_WIDTH - static_cast<int16_t>(iconW)) / 2 - iconX, y);
  display.print(text);
  display.setFont();
  display.setTextSize(1);
}

bool splitTimePeriod(const char *text, char *time, size_t timeSize,
                     const char *&period) {
  period = "";
  if (text == nullptr || time == nullptr || timeSize == 0) {
    return false;
  }
  const size_t length = strlen(text);
  const bool hasPeriod =
      length >= 3 && text[length - 3] == ' ' && text[length - 1] == 'M' &&
      (text[length - 2] == 'A' || text[length - 2] == 'P');
  const size_t timeLength = hasPeriod ? length - 3 : length;
  if (timeLength >= timeSize) {
    return false;
  }
  memcpy(time, text, timeLength);
  time[timeLength] = '\0';
  if (hasPeriod) {
    period = text + length - 2;
  }
  return true;
}

/// Placement of the clock text; shared by drawing and the ULP digit lookup.
struct ClockTextLayout {
  char visibleTime[16] = {};
  const char *period = "";
  int16_t timeLeft = 0;
  int16_t timeX = 0;
  int16_t timeY = 0;
  uint16_t timeW = 0;
  uint16_t timeH = 0;
  int16_t periodX = 0;
  int16_t periodY = 0;
  uint16_t periodW = 0;
  uint16_t periodH = 0;
};

/// Measures with the built-in font, which the caller must have selected.
ClockTextLayout measureClockText(AppDisplay &display, const char *timeText) {
  ClockTextLayout layout;
  if (!splitTimePeriod(timeText != nullptr ? timeText : "", layout.visibleTime,
                       sizeof(layout.visibleTime), layout.period)) {
    layout.visibleTime[0] = '\0';
  }

  display.setTextSize(kClockTextSize);
  display.getTextBounds(layout.visibleTime, 0, kClockY, &layout.timeX,
                        &layout.timeY, &layout.timeW, &layout.timeH);
  display.setTextSize(kPeriodTextSize);
  display.getTextBounds(layout.period, 0, 0, &layout.periodX, &layout.periodY,
                        &layout.periodW, &layout.periodH);

  const int16_t gap = layout.periodW > 0 ? kPeriodGap : 0;
  const int16_t groupW = static_cast<int16_t>(layout.timeW) + gap +
                         static_cast<int16_t>(layout.periodW);
  layout.timeLeft = (EPD_WIDTH - groupW) / 2;
  return layout;
}

// Cell and glyph size of the built-in GFX font at text size 1.
constexpr int16_t kFontCellWidth = 6;
constexpr uint8_t kFontGlyphWidth = 5;
constexpr uint8_t kFontGlyphHeight = 7;

/// Captures one built-in font glyph by letting GFX draw it at size 1.
class GlyphProbe : public Adafruit_GFX {
public:
  GlyphProbe() : Adafruit_GFX(ULP_CLOCK_GLYPH_COLUMNS, ULP_CLOCK_GLYPH_ROWS) {}

  void drawPixel(int16_t x, int16_t y, uint16_t color) override {
    if (color != 0 && x >= 0 && x < ULP_CLOCK_GLYPH_COLUMNS && y >= 0 &&
        y < ULP_CLOCK_GLYPH_ROWS) {
      rows[y] |= static_cast<uint8_t>(0x80U >> x);
    }
  }

  uint8_t rows[ULP_CLOCK_GLYPH_ROWS] = {};
};

} // namespace

void lockscreenLayoutConfigReload() {
  lockscreenConfig = LockscreenLayoutConfig{};
  char value[CONFIG_VALUE_MAX];
  if (configGet("lockscreen.topIcon", value, sizeof(value)) &&
      value[0] != '\0') {
    lockscreenConfig.topIcon = value[0];
  }
  if (configGet("lockscreen.date", value, sizeof(value))) {
    lockscreenConfig.showDate =
        parseBoolValue(value, lockscreenConfig.showDate);
  }
}

const LockscreenLayoutConfig &lockscreenLayoutConfig() {
  return lockscreenConfig;
}

void drawLockscreenSleepScreen(AppDisplay &display) {
  display.fillScreen(0);
  drawCenteredIcon(display, lockscreenConfig.topIcon, 114, 2);
}

void drawLockscreenClockScreen(AppDisplay &display, const char *timeText,
                               const char *dateText, bool timeEstimated) {
  display.fillScreen(0);
  const bool contentDrawn = drawLockscreenContent(display);
  if (!contentDrawn && lockscreenConfig.topIcon != '\0') {
    drawCenteredIcon(display, lockscreenConfig.topIcon, 42, 1);
  }

  display.setFont();
  display.setTextColor(1);
  const ClockTextLayout layout = measureClockText(display, timeText);

  display.setTextSize(kClockTextSize);
  display.setCursor(layout.timeLeft - layout.timeX, kClockY);
  display.print(layout.visibleTime);
  const int16_t timeRight =
      layout.timeLeft + static_cast<int16_t>(layout.timeW);
  if (layout.periodW > 0) {
    const int16_t timeBottom =
        layout.timeY + static_cast<int16_t>(layout.timeH);
    display.setTextSize(kPeriodTextSize);
    display.setCursor(timeRight + kPeriodGap - layout.periodX,
                      timeBottom - static_cast<int16_t>(layout.periodH) -
                          layout.periodY);
    display.print(layout.period);
  }
  if (timeEstimated && layout.timeW > 0) {
    display.drawLine(layout.timeLeft, layout.timeY - 3, timeRight - 1,
                     layout.timeY - 3, 1);
  }
  if (lockscreenConfig.showDate) {
    display.setTextSize(1);
    drawCenteredText(display, dateText != nullptr ? dateText : "", 140);
  }
  display.setTextSize(1);
}

bool lockscreenClockMinuteDigits(AppDisplay &display, const char *timeText,
                                 UlpClockDigits &out) {
  out = UlpClockDigits{};
  display.setFont();
  const ClockTextLayout layout = measureClockText(display, timeText);
  display.setTextSize(1);

  // The minute is always the last two characters of the visible time.
  const size_t length = strlen(layout.visibleTime);
  if (length < 2 || !isdigit(static_cast<unsigned char>(
                        layout.visibleTime[length - 2])) ||
      !isdigit(static_cast<unsigned char>(layout.visibleTime[length - 1]))) {
    return false;
  }
  const int16_t cellWidth = kFontCellWidth * kClockTextSize;
  const int16_t tensLeft = layout.timeLeft - layout.timeX +
                           static_cast<int16_t>(length - 2) * cellWidth;
  if (tensLeft < 0 || tensLeft + 2 * cellWidth > EPD_WIDTH) {
    return false;
  }

  out.x[0] = static_cast<uint8_t>(tensLeft);
  out.x[1] = static_cast<uint8_t>(tensLeft + cellWidth);
  out.y = static_cast<uint8_t>(kClockY);
  out.width = kFontGlyphWidth;
  out.height = kFontGlyphHeight;
  out.scale = kClockTextSize;
  out.inverted = display.isInverted() ? 1 : 0;
  for (uint8_t digit = 0; digit < 10; digit++) {
    GlyphProbe probe;
    const char text[2] = {static_cast<char>('0' + digit), '\0'};
    probe.setTextColor(1);
    probe.setCursor(0, 0);
    probe.print(text);
    memcpy(out.rows[digit], probe.rows, sizeof(out.rows[digit]));
  }
  return true;
}
