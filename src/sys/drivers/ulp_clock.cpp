#include "sys/drivers/ulp_clock.h"

#include <Arduino.h>

#include <cstring>

#if defined(ARDUINO_ARCH_ESP32) && defined(CONFIG_IDF_TARGET_ESP32S3) &&      \
    __has_include("sys/ulp/ulp_clock_image.h")
#define ULP_CLOCK_BUILT 1
#else
// No program image (tools/build-ulp.sh found no compiler) or not this board.
#define ULP_CLOCK_BUILT 0
#endif

#if ULP_CLOCK_BUILT

#include "sys/ulp/ulp_clock_image.h"

#include <esp_attr.h>
#include <esp_private/esp_clk.h>
#include <esp_rom_sys.h>
#include <soc/rtc.h>
#include <soc/rtc_cntl_reg.h>
#include <soc/soc.h>

static_assert(sizeof(UlpClockShared) == ULP_CLOCK_LOAD_OFFSET,
              "ULP image was built from a different ulp_clock_shared.h");

namespace {

constexpr uint16_t kStateMagic = 0x5543U; // UC
// Redraws allowed before a span has been verified on this hardware.
constexpr uint16_t kProbationUpdates = 2;
// Afterwards only the caller's resync interval bounds a span.
constexpr uint16_t kTrustedUpdates = UINT16_MAX;
// The main CPU must be asleep before the coprocessor first touches the panel.
constexpr uint32_t kStartGuardMs = 300;
// Far longer than a healthy redraw, which takes about a second.
constexpr uint32_t kStopTimeoutMs = 12000;
constexpr uint32_t kMinMainWakeUs = 1000000;
constexpr uint32_t kRiscvRegT0 = 5;

struct RetainedState {
  uint16_t magic;
  uint16_t planned;
  uint8_t armed;
  uint8_t trusted;
  uint8_t disabled;
  uint8_t stuck;
};

RTC_FAST_ATTR RetainedState state;
// The linker places this after the 512 bytes the core reserves at the start
// of RTC slow memory; the build fails if it does not fit.
RTC_SLOW_ATTR uint32_t imageWords[(ULP_CLOCK_IMAGE_BYTES + 3) / 4];
uint8_t *const image = reinterpret_cast<uint8_t *>(imageWords);
uint64_t mainWakeTick = 0;
bool prepared = false;

UlpClockShared &shared() {
  return *reinterpret_cast<UlpClockShared *>(imageWords);
}

RetainedState &validState() {
  if (state.magic != kStateMagic) {
    state = RetainedState{};
    state.magic = kStateMagic;
  }
  return state;
}

uint32_t ticksFromMs(uint32_t ms, uint32_t slowClockPeriod) {
  return static_cast<uint32_t>(
      rtc_time_us_to_slowclk(static_cast<uint64_t>(ms) * 1000ULL,
                             slowClockPeriod));
}

void stopWakeTimer() {
  CLEAR_PERI_REG_MASK(RTC_CNTL_ULP_CP_TIMER_REG, RTC_CNTL_ULP_CP_SLP_TIMER_EN);
}

/// Plants `lui t0, hi; jalr x0, lo(t0)` at the coprocessor reset vector.
void writeResetJump() {
  const uint32_t entry = static_cast<uint32_t>(
      reinterpret_cast<uintptr_t>(image) - SOC_RTC_DATA_LOW +
      ULP_CLOCK_ENTRY_OFFSET);
  const uint32_t high = (entry + 0x800U) >> 12;
  const uint32_t low = entry & 0xFFFU;
  volatile uint32_t *reset = reinterpret_cast<volatile uint32_t *>(
      static_cast<uintptr_t>(SOC_RTC_DATA_LOW));
  reset[0] = (high << 12) | (kRiscvRegT0 << 7) | 0x37U;
  reset[1] = (low << 20) | (kRiscvRegT0 << 15) | 0x67U;
}

/// ESP-IDF's ulp_riscv_run() for the ESP32-S3, which the Arduino core does
/// not compile in. The order is deliberate: selecting the RISC-V core last
/// avoids a main CPU hang (IDF-4510).
void runCoprocessor(uint32_t firstSleepTicks) {
  SET_PERI_REG_MASK(RTC_CNTL_COCPU_CTRL_REG, RTC_CNTL_COCPU_SHUT_RESET_EN);
  SET_PERI_REG_MASK(RTC_CNTL_COCPU_CTRL_REG, RTC_CNTL_COCPU_CLK_FO);
  stopWakeTimer();
  esp_rom_delay_us(20);
  SET_PERI_REG_MASK(RTC_CNTL_COCPU_CTRL_REG, RTC_CNTL_COCPU_DONE_FORCE);
  SET_PERI_REG_MASK(RTC_CNTL_COCPU_CTRL_REG, RTC_CNTL_COCPU_CLKGATE_EN);

  REG_SET_FIELD(RTC_CNTL_ULP_CP_TIMER_1_REG, RTC_CNTL_ULP_CP_TIMER_SLP_CYCLE,
                firstSleepTicks);
  CLEAR_PERI_REG_MASK(RTC_CNTL_ULP_CP_CTRL_REG,
                      RTC_CNTL_ULP_CP_FORCE_START_TOP);
  SET_PERI_REG_MASK(RTC_CNTL_ULP_CP_TIMER_REG, RTC_CNTL_ULP_CP_SLP_TIMER_EN);

  CLEAR_PERI_REG_MASK(RTC_CNTL_COCPU_CTRL_REG, RTC_CNTL_COCPU_SEL);
  esp_rom_delay_us(20);
  REG_WRITE(RTC_CNTL_INT_CLR_REG,
            RTC_CNTL_COCPU_INT_CLR | RTC_CNTL_COCPU_TRAP_INT_CLR |
                RTC_CNTL_ULP_CP_INT_CLR);
}

/// Parks a coprocessor that never released the panel.
void holdCoprocessorInReset() {
  SET_PERI_REG_MASK(RTC_CNTL_COCPU_CTRL_REG, RTC_CNTL_COCPU_DONE);
  SET_PERI_REG_MASK(RTC_CNTL_COCPU_CTRL_REG, RTC_CNTL_COCPU_SHUT_RESET_EN);
}

} // namespace

uint16_t ulpClockUpdateLimit() {
  const RetainedState &current = validState();
  if (current.disabled != 0) {
    return 0;
  }
  return current.trusted != 0 ? kTrustedUpdates : kProbationUpdates;
}

bool ulpClockPrepare(const UlpClockRequest &request, const uint8_t *frame,
                     size_t frameBytes, const uint8_t *waveform) {
  prepared = false;
  const uint32_t slowClockPeriod = esp_clk_slowclk_cal_get();
  if (frame == nullptr || waveform == nullptr ||
      frameBytes != ULP_CLOCK_FRAME_BYTES || request.updates == 0 ||
      request.updates > ulpClockUpdateLimit() || request.shownMinute > 59 ||
      !ulpClockDigitsFit(&request.digits) || slowClockPeriod == 0) {
    return false;
  }

  memset(imageWords, 0, sizeof(imageWords));
  memcpy(image + ULP_CLOCK_LOAD_OFFSET, ulpClockProgram,
         sizeof(ulpClockProgram));
  UlpClockShared &next = shared();
  next.digits = request.digits;
  next.minute = request.shownMinute;
  next.remaining = request.updates;
  memcpy(next.waveform, waveform, sizeof(next.waveform));
  memcpy(next.frame, frame, sizeof(next.frame));

  // Redrawing the minute already shown must change nothing. Otherwise the
  // digit description does not match what the lockscreen really rendered and
  // the coprocessor would corrupt the clock.
  ulpClockDrawMinute(&next, request.shownMinute);
  if (memcmp(next.frame, frame, sizeof(next.frame)) != 0) {
    return false;
  }

  next.ticksPerMinute = ticksFromMs(60000, slowClockPeriod);
  next.ticksPerMs = ticksFromMs(1, slowClockPeriod);
  if (next.ticksPerMs == 0) {
    return false;
  }
  const uint64_t now = rtc_time_get();
  const bool minuteOver = request.msUntilNextMinute <= 0;
  const uint32_t boundaryTicks = ticksFromMs(
      static_cast<uint32_t>(minuteOver ? -request.msUntilNextMinute
                                       : request.msUntilNextMinute),
      slowClockPeriod);
  next.nextTick = static_cast<uint32_t>(now) +
                  (minuteOver ? 0U - boundaryTicks : boundaryTicks);
  mainWakeTick = now + ticksFromMs(request.msUntilMainWake, slowClockPeriod);

  validState().planned = request.updates;
  prepared = true;
  return true;
}

uint64_t ulpClockStart() {
  if (!prepared) {
    return kMinMainWakeUs;
  }
  prepared = false;
  const uint32_t slowClockPeriod = esp_clk_slowclk_cal_get();
  const uint64_t now = rtc_time_get();
  const UlpClockShared &next = shared();

  const int32_t untilMinute =
      static_cast<int32_t>(next.nextTick - static_cast<uint32_t>(now));
  const uint32_t guardTicks = next.ticksPerMs * kStartGuardMs;
  uint32_t firstSleepTicks =
      untilMinute > static_cast<int32_t>(guardTicks)
          ? static_cast<uint32_t>(untilMinute)
          : guardTicks;
  if (firstSleepTicks > RTC_CNTL_ULP_CP_TIMER_SLP_CYCLE_V) {
    firstSleepTicks = RTC_CNTL_ULP_CP_TIMER_SLP_CYCLE_V;
  }

  validState().armed = 1;
  writeResetJump();
  runCoprocessor(firstSleepTicks);

  const uint64_t wakeUs =
      mainWakeTick > now
          ? rtc_time_slowclk_to_us(mainWakeTick - now, slowClockPeriod)
          : 0;
  return wakeUs > kMinMainWakeUs ? wakeUs : kMinMainWakeUs;
}

void ulpClockStop() {
  stopWakeTimer();
  RetainedState &current = validState();
  if (current.armed == 0) {
    return;
  }
  // Set stop before reading busy; the program does the opposite, so a run
  // that starts right now sees the flag and leaves the pins alone.
  UlpClockShared &running = shared();
  running.stop = 1;
  const unsigned long startedAt = millis();
  while (running.busy != 0) {
    if (millis() - startedAt >= kStopTimeoutMs) {
      holdCoprocessorInReset();
      current.stuck = 1;
      break;
    }
    delay(2);
  }
}

UlpClockReport ulpClockTakeReport(bool wokeFromTimer) {
  UlpClockReport report;
  RetainedState &current = validState();
  if (current.armed == 0) {
    return report;
  }
  const UlpClockShared &finished = shared();
  report.armed = true;
  report.updatesDone = finished.done;
  report.frameKnown = finished.failed == 0 && current.stuck == 0 &&
                      finished.done <= current.planned;

  if (!report.frameKnown ||
      (wokeFromTimer && finished.done != current.planned)) {
    // The clock would silently go stale; return to main CPU wakes for good.
    current.disabled = 1;
  } else if (wokeFromTimer) {
    current.trusted = 1;
  }
  current.armed = 0;
  current.stuck = 0;
  return report;
}

#else

uint16_t ulpClockUpdateLimit() { return 0; }

bool ulpClockPrepare(const UlpClockRequest &, const uint8_t *, size_t,
                     const uint8_t *) {
  return false;
}

uint64_t ulpClockStart() { return 0; }

void ulpClockStop() {}

UlpClockReport ulpClockTakeReport(bool) { return UlpClockReport(); }

#endif
