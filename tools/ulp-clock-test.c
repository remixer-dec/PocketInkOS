/// Host test for the ULP clock program: runs the real coprocessor code against
/// a simulated RTC clock, wake timer and e-paper controller.
///
///   gcc tools/ulp-clock-test.c -o /tmp/ulp-clock-test && /tmp/ulp-clock-test
#define ULP_CLOCK_HOST_TEST 1
#include "../src/sys/ulp/ulp_clock_program.c"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TICKS_PER_MS 136U
#define TICKS_PER_MINUTE (TICKS_PER_MS * 60000U)
#define MS_TO_FIRST_MINUTE 20000U
#define REFRESH_MS 300U
// Time between a refresh command and BUSY rising.
#define BUSY_LATENCY_TICKS 40U
#define WRITES_PER_TICK 40U

#define CHECK(condition)                                                      \
  do {                                                                        \
    if (!(condition)) {                                                       \
      fprintf(stderr, "[ulp-clock-test] line %d: %s\n", __LINE__, #condition); \
      exit(1);                                                                \
    }                                                                         \
  } while (0)

typedef enum { PANEL_OK, PANEL_ALWAYS_BUSY, PANEL_NEVER_BUSY } PanelFault;

UlpClockShared ulpClockShared;

static struct {
  uint64_t now;
  uint64_t latched;
  uint32_t output;
  uint32_t outputEnable;
  uint32_t wakeTimer;
  uint32_t wakeTimerCycles;
  uint32_t control;
  uint32_t alarmLow;
  uint32_t alarmHigh;
  uint32_t writes;
} chip;

static struct {
  PanelFault fault;
  uint64_t busyFrom;
  uint64_t busyUntil;
  uint32_t shift;
  uint32_t bits;
  uint32_t command;
  uint32_t position;
  uint32_t refreshes;
  uint8_t target[ULP_CLOCK_FRAME_BYTES];
  uint8_t previous[ULP_CLOCK_FRAME_BYTES];
  uint8_t glass[ULP_CLOCK_FRAME_BYTES];
} panel;

static int pinLevel(uint32_t pin) { return (chip.output & PIN_MASK(pin)) != 0; }

static int panelPowered(void) { return !pinLevel(PIN_PANEL_POWER); }

static int panelBusy(void) {
  if (panel.fault != PANEL_OK) {
    return panel.fault == PANEL_ALWAYS_BUSY;
  }
  return chip.now >= panel.busyFrom && chip.now < panel.busyUntil;
}

static void panelReceive(uint8_t value) {
  if (!pinLevel(PIN_DC)) {
    CHECK(panel.fault != PANEL_OK || !panelBusy());
    panel.command = value;
    panel.position = 0;
    if (value == 0x20) {
      // The refresh must start from the image that is really on the glass.
      CHECK(memcmp(panel.previous, panel.glass, sizeof(panel.glass)) == 0);
      memcpy(panel.glass, panel.target, sizeof(panel.glass));
      panel.refreshes++;
      panel.busyFrom = chip.now + BUSY_LATENCY_TICKS;
      panel.busyUntil = panel.busyFrom + REFRESH_MS * TICKS_PER_MS;
    }
    return;
  }
  if (panel.position < ULP_CLOCK_FRAME_BYTES) {
    if (panel.command == 0x24) {
      panel.target[panel.position] = value;
    } else if (panel.command == 0x26) {
      panel.previous[panel.position] = value;
    }
  }
  panel.position++;
}

uint32_t ulpHostRead(uint32_t address) {
  chip.now++;
  switch (address) {
  case RTC_CNTL_TIME_LOW0_REG:
    return (uint32_t)chip.latched;
  case RTC_CNTL_TIME_HIGH0_REG:
    return (uint32_t)(chip.latched >> 32);
  case RTC_GPIO_IN_REG:
    return panelBusy() ? PIN_MASK(PIN_BUSY) : 0;
  case RTC_CNTL_ULP_CP_TIMER_REG:
    return chip.wakeTimer;
  case RTC_CNTL_COCPU_CTRL_REG:
    return chip.control;
  default:
    return 0;
  }
}

void ulpHostWrite(uint32_t address, uint32_t value) {
  const int clockWasHigh = pinLevel(PIN_SCK);
  if (++chip.writes % WRITES_PER_TICK == 0) {
    chip.now++;
  }
  switch (address) {
  case RTC_CNTL_TIME_UPDATE_REG:
    chip.latched = chip.now;
    return;
  case RTC_CNTL_SLP_TIMER0_REG:
    chip.alarmLow = value;
    return;
  case RTC_CNTL_SLP_TIMER1_REG:
    chip.alarmHigh = value;
    return;
  case RTC_CNTL_ULP_CP_TIMER_REG:
    chip.wakeTimer = value;
    return;
  case RTC_CNTL_ULP_CP_TIMER_1_REG:
    chip.wakeTimerCycles = value >> RTC_CNTL_ULP_CP_TIMER_SLP_CYCLE_SHIFT;
    return;
  case RTC_CNTL_COCPU_CTRL_REG:
    chip.control = value;
    return;
  case RTC_GPIO_ENABLE_W1TS_REG:
    chip.outputEnable |= value;
    return;
  case RTC_GPIO_ENABLE_W1TC_REG:
    chip.outputEnable &= ~value;
    return;
  case RTC_GPIO_OUT_W1TS_REG:
    chip.output |= value;
    break;
  case RTC_GPIO_OUT_W1TC_REG:
    chip.output &= ~value;
    break;
  default:
    CHECK(!"write to an unexpected register");
  }

  if (value == PIN_MASK(PIN_PANEL_POWER) && !panelPowered()) {
    // Cutting power during a refresh would leave a half-drawn image.
    CHECK(panel.fault != PANEL_OK || chip.now >= panel.busyUntil);
  }
  if (pinLevel(PIN_CS)) {
    panel.bits = 0;
  } else if (!clockWasHigh && pinLevel(PIN_SCK)) {
    CHECK(panelPowered());
    CHECK((chip.outputEnable & SIGNAL_PINS) == SIGNAL_PINS);
    panel.shift = (panel.shift << 1) | (uint32_t)pinLevel(PIN_MOSI);
    if (++panel.bits == 8) {
      panel.bits = 0;
      panelReceive((uint8_t)panel.shift);
    }
  }
}

static void arm(uint64_t now, uint8_t minute, uint16_t updates,
                PanelFault fault) {
  memset(&chip, 0, sizeof(chip));
  memset(&panel, 0, sizeof(panel));
  memset(&ulpClockShared, 0, sizeof(ulpClockShared));
  chip.now = now;
  chip.output = PIN_MASK(PIN_PANEL_POWER);
  chip.wakeTimer = RTC_CNTL_ULP_CP_SLP_TIMER_EN;
  panel.fault = fault;

  UlpClockDigits *digits = &ulpClockShared.digits;
  *digits = (UlpClockDigits){
      .x = {100, 124}, .y = 104, .width = 5, .height = 7, .scale = 4};
  for (uint32_t digit = 0; digit < 10; digit++) {
    for (uint32_t row = 0; row < digits->height; row++) {
      digits->rows[digit][row] = (uint8_t)((digit * 37 + row * 59 + 1) & 0xF8);
    }
  }
  CHECK(ulpClockDigitsFit(digits));
  memset(ulpClockShared.frame, 0xFF, sizeof(ulpClockShared.frame));
  ulpClockShared.frame[10] = 0x5A; // content outside the digits
  ulpClockDrawMinute(&ulpClockShared, minute);
  memcpy(panel.glass, ulpClockShared.frame, sizeof(panel.glass));

  ulpClockShared.minute = minute;
  ulpClockShared.remaining = updates;
  ulpClockShared.ticksPerMs = TICKS_PER_MS;
  ulpClockShared.ticksPerMinute = TICKS_PER_MINUTE;
  ulpClockShared.nextTick =
      (uint32_t)now + MS_TO_FIRST_MINUTE * TICKS_PER_MS;
  chip.wakeTimerCycles = MS_TO_FIRST_MINUTE * TICKS_PER_MS;
}

/// Runs the program every time the wake timer fires, until it stops itself.
static void runUntilStopped(void) {
  for (uint32_t runs = 0; chip.wakeTimer & RTC_CNTL_ULP_CP_SLP_TIMER_EN;
       runs++) {
    CHECK(runs < 200);
    chip.now += chip.wakeTimerCycles;
    ulpClockMain();
    CHECK(!ulpClockShared.busy);
    CHECK(!panelPowered());
    CHECK((chip.outputEnable & SIGNAL_PINS) == 0);
  }
}

static void testKeepsTime(uint64_t start) {
  const uint8_t firstMinute = 45;
  const uint16_t updates = 29;
  arm(start, firstMinute, updates, PANEL_OK);
  UlpClockShared expected = ulpClockShared;
  ulpClockDrawMinute(&expected, (firstMinute + updates) % 60);
  runUntilStopped();

  CHECK(ulpClockShared.done == updates);
  CHECK(ulpClockShared.remaining == 0);
  CHECK(!ulpClockShared.failed);
  CHECK(ulpClockShared.minute == (firstMinute + updates) % 60);
  CHECK(panel.refreshes == updates);
  CHECK(memcmp(panel.glass, expected.frame, sizeof(panel.glass)) == 0);
  CHECK(chip.alarmHigh == 0); // the main CPU's alarm was left alone
  const uint64_t lastMinute = start + MS_TO_FIRST_MINUTE * TICKS_PER_MS +
                              (uint64_t)(updates - 1) * TICKS_PER_MINUTE;
  CHECK(chip.now >= lastMinute);
  CHECK(chip.now - lastMinute < 2000U * TICKS_PER_MS);
}

static void testFailureWakesMainCpu(PanelFault fault, uint64_t start) {
  arm(start, 3, 5, fault);
  runUntilStopped();
  CHECK(ulpClockShared.failed);
  CHECK(ulpClockShared.done == 0);
  CHECK(chip.alarmHigh & RTC_CNTL_MAIN_TIMER_ALARM_EN);
  const uint64_t alarm =
      ((uint64_t)(chip.alarmHigh & 0xFFFFU) << 32) | chip.alarmLow;
  CHECK(alarm > chip.now);
  CHECK(alarm - chip.now <= FAILURE_WAKE_DELAY_MS * TICKS_PER_MS);
}

static void testStopLeavesPinsAlone(void) {
  arm(1000, 3, 5, PANEL_OK);
  chip.now += chip.wakeTimerCycles;
  ulpClockShared.stop = 1;
  ulpClockMain();
  CHECK(ulpClockShared.done == 0);
  CHECK(!ulpClockShared.busy);
  CHECK(chip.outputEnable == 0);
  CHECK(!panelPowered());
}

int main(void) {
  const uint64_t beforeWrap = 0xFFFFFFFFULL;
  testKeepsTime(1000);
  // The program only keeps the low 32 bits of the RTC counter.
  testKeepsTime(beforeWrap - 90000ULL * TICKS_PER_MS);
  testFailureWakesMainCpu(PANEL_ALWAYS_BUSY, 1000);
  testFailureWakesMainCpu(PANEL_NEVER_BUSY, 1000);
  testFailureWakesMainCpu(PANEL_NEVER_BUSY,
                          beforeWrap - 20350ULL * TICKS_PER_MS);
  testStopLeavesPinsAlone();
  printf("[ulp-clock-test] OK\n");
  return 0;
}
