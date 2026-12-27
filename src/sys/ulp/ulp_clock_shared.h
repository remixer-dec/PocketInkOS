/// Memory contract between the main firmware and the ULP clock program. The
/// struct sits at the start of the coprocessor image in RTC slow memory, so
/// both sides must be built from this exact header. Plain C: it is compiled by
/// the RISC-V ULP toolchain as well as the firmware.
#ifndef ULP_CLOCK_SHARED_H
#define ULP_CLOCK_SHARED_H

#include <stdint.h>

#define ULP_CLOCK_PANEL_WIDTH 200
#define ULP_CLOCK_PANEL_HEIGHT 200
#define ULP_CLOCK_ROW_BYTES (ULP_CLOCK_PANEL_WIDTH / 8)
#define ULP_CLOCK_FRAME_BYTES (ULP_CLOCK_ROW_BYTES * ULP_CLOCK_PANEL_HEIGHT)
#define ULP_CLOCK_WAVEFORM_BYTES 159
#define ULP_CLOCK_GLYPH_ROWS 8
#define ULP_CLOCK_GLYPH_COLUMNS 8

/// How the two minute digits are drawn: an unscaled bitmap font, an integer
/// scale and the top-left pixel of each digit. Filled in by the lockscreen
/// layout so the coprocessor never duplicates presentation rules.
typedef struct {
  /// Left pixel of the tens and ones digit.
  uint8_t x[2];
  /// Top pixel shared by both digits.
  uint8_t y;
  /// Glyph size in unscaled pixels.
  uint8_t width;
  uint8_t height;
  /// Each glyph pixel covers scale x scale panel pixels.
  uint8_t scale;
  /// Nonzero when ink is drawn white on a black background.
  uint8_t inverted;
  /// One byte per glyph row, most significant bit is the left column.
  uint8_t rows[10][ULP_CLOCK_GLYPH_ROWS];
} UlpClockDigits;

typedef struct {
  /// Low 32 bits of the RTC slow-clock counter at the next minute boundary.
  /// Compared with wrap-safe signed differences only.
  uint32_t nextTick;
  uint32_t ticksPerMinute;
  uint32_t ticksPerMs;
  /// Minute redraws the coprocessor still owes before the main CPU wakes.
  uint16_t remaining;
  /// Redraws completed since the program was armed.
  uint16_t done;
  /// Minute of the hour currently shown on the panel.
  uint8_t minute;
  /// Set by the main CPU to claim the panel; the coprocessor then stays idle.
  volatile uint8_t stop;
  /// Set by the coprocessor while it may be driving the panel pins.
  volatile uint8_t busy;
  /// Set when the panel stopped answering; the frame is then unknown.
  uint8_t failed;
  UlpClockDigits digits;
  /// Partial-refresh waveform, copied from the panel driver.
  uint8_t waveform[ULP_CLOCK_WAVEFORM_BYTES];
  /// Image currently on the panel, in the driver's framebuffer layout.
  uint8_t frame[ULP_CLOCK_FRAME_BYTES];
} UlpClockShared;

/// Reports whether both digits lie fully inside the panel.
static inline int ulpClockDigitsFit(const UlpClockDigits *digits) {
  if (digits->scale == 0 || digits->width == 0 || digits->height == 0 ||
      digits->width > ULP_CLOCK_GLYPH_COLUMNS ||
      digits->height > ULP_CLOCK_GLYPH_ROWS) {
    return 0;
  }
  const uint32_t pixelWidth = (uint32_t)digits->width * digits->scale;
  const uint32_t pixelHeight = (uint32_t)digits->height * digits->scale;
  return digits->x[0] + pixelWidth <= ULP_CLOCK_PANEL_WIDTH &&
         digits->x[1] + pixelWidth <= ULP_CLOCK_PANEL_WIDTH &&
         digits->y + pixelHeight <= ULP_CLOCK_PANEL_HEIGHT;
}

/// Redraws both minute digits into the frame. The firmware runs the same code
/// before arming to prove it reproduces the frame it actually rendered.
static inline void ulpClockDrawMinute(UlpClockShared *shared, uint8_t minute) {
  const UlpClockDigits *digits = &shared->digits;
  const uint8_t values[2] = {(uint8_t)(minute / 10U), (uint8_t)(minute % 10U)};
  for (uint32_t slot = 0; slot < 2; slot++) {
    const uint8_t *rows = digits->rows[values[slot]];
    for (uint32_t row = 0; row < digits->height; row++) {
      for (uint32_t column = 0; column < digits->width; column++) {
        const uint32_t ink = (rows[row] >> (7U - column)) & 1U;
        // A cleared framebuffer bit is black.
        const uint32_t black = ink != (digits->inverted != 0);
        for (uint32_t dy = 0; dy < digits->scale; dy++) {
          const uint32_t y = digits->y + row * digits->scale + dy;
          for (uint32_t dx = 0; dx < digits->scale; dx++) {
            const uint32_t x = digits->x[slot] + column * digits->scale + dx;
            uint8_t *cell = &shared->frame[y * ULP_CLOCK_ROW_BYTES + (x >> 3)];
            const uint8_t mask = (uint8_t)(0x80U >> (x & 7U));
            if (black) {
              *cell &= (uint8_t)~mask;
            } else {
              *cell |= mask;
            }
          }
        }
      }
    }
  }
}

#endif
