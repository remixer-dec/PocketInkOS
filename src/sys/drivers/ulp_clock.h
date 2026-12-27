/// Loads and supervises the ULP RISC-V program that redraws the lockscreen
/// minute digits during deep sleep (sys/ulp/ulp_clock_program.c).
///
/// The Arduino core is built for the ULP FSM with 512 reserved bytes, so this
/// driver starts the RISC-V coprocessor itself: the image lives in a linker
/// allocated RTC slow buffer and a two-instruction jump at address zero leads
/// into it. The coprocessor is never trusted blindly: every run is checked on
/// the next wake, and a failed one disables the feature until a power cycle.
#ifndef ULP_CLOCK_H
#define ULP_CLOCK_H

#include "sys/ulp/ulp_clock_shared.h"

#include <stddef.h>
#include <stdint.h>

/// One deep-sleep span handed to the coprocessor.
struct UlpClockRequest {
  UlpClockDigits digits = {};
  /// Minute of the hour drawn in the frame.
  uint8_t shownMinute = 0;
  /// Minute redraws the coprocessor performs before the main CPU wakes.
  uint16_t updates = 0;
  /// Time until the shown minute ends; not positive when it already has.
  int32_t msUntilNextMinute = 0;
  /// Time until the main CPU must wake again.
  uint32_t msUntilMainWake = 0;
};

/// Outcome of the span that ended with this boot.
struct UlpClockReport {
  /// False when the coprocessor was not driving the clock.
  bool armed = false;
  /// False when a redraw failed part-way and the panel image is unknown.
  bool frameKnown = false;
  /// Minute redraws completed since the frame was handed over.
  uint16_t updatesDone = 0;
};

/// Largest number of redraws accepted right now; zero when the program is not
/// built in or was disabled. Stays small until one span has been verified.
uint16_t ulpClockUpdateLimit();
/// Loads the program with the frame currently on the panel. Returns false,
/// leaving the coprocessor idle, when the request cannot be honoured exactly.
bool ulpClockPrepare(const UlpClockRequest &request, const uint8_t *frame,
                     size_t frameBytes, const uint8_t *waveform);
/// Starts the prepared program and returns the main CPU wake timer value.
/// Call once the panel pins belong to the RTC domain, right before sleeping.
uint64_t ulpClockStart();
/// Stops the coprocessor and waits until it has let go of the panel pins.
/// Safe on every boot, including ones where it never ran.
void ulpClockStop();
/// Returns the stopped span's outcome once. A timer wake means the span ran to
/// its planned end, so only then is it judged complete or broken.
UlpClockReport ulpClockTakeReport(bool wokeFromTimer);

#endif
