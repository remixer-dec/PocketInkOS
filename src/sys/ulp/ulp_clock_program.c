/// ULP RISC-V program that keeps the lockscreen clock ticking while the main
/// CPU stays in deep sleep. Once a minute it powers the e-paper panel, redraws
/// the two minute digits with a partial refresh and cuts panel power again.
///
/// Built by tools/build-ulp.sh, never by the Arduino sketch. The image is
/// position independent: the firmware copies it into RTC slow memory wherever
/// its linker placed the buffer, so no absolute addresses may be stored in
/// data (no pointer tables, no jump tables).
#include "ulp_clock_shared.h"

// Board wiring (RTC GPIO numbers equal GPIO numbers on the ESP32-S3).
#define PIN_PANEL_POWER 6 // active low
#define PIN_BUSY 8
#define PIN_RESET 9
#define PIN_DC 10
#define PIN_CS 11
#define PIN_SCK 12
#define PIN_MOSI 13

// RTC peripherals as seen from the coprocessor's address space.
#define RTC_CNTL_BASE 0x8000U
#define RTC_IO_BASE 0xA400U
#define RTC_CNTL_SLP_TIMER0_REG (RTC_CNTL_BASE + 0x04U)
#define RTC_CNTL_SLP_TIMER1_REG (RTC_CNTL_BASE + 0x08U)
#define RTC_CNTL_TIME_UPDATE_REG (RTC_CNTL_BASE + 0x0CU)
#define RTC_CNTL_TIME_LOW0_REG (RTC_CNTL_BASE + 0x10U)
#define RTC_CNTL_TIME_HIGH0_REG (RTC_CNTL_BASE + 0x14U)
#define RTC_CNTL_ULP_CP_TIMER_REG (RTC_CNTL_BASE + 0xFCU)
#define RTC_CNTL_COCPU_CTRL_REG (RTC_CNTL_BASE + 0x104U)
#define RTC_CNTL_ULP_CP_TIMER_1_REG (RTC_CNTL_BASE + 0x134U)
#define RTC_GPIO_OUT_W1TS_REG (RTC_IO_BASE + 0x04U)
#define RTC_GPIO_OUT_W1TC_REG (RTC_IO_BASE + 0x08U)
#define RTC_GPIO_ENABLE_W1TS_REG (RTC_IO_BASE + 0x10U)
#define RTC_GPIO_ENABLE_W1TC_REG (RTC_IO_BASE + 0x14U)
#define RTC_GPIO_IN_REG (RTC_IO_BASE + 0x24U)

#define RTC_CNTL_MAIN_TIMER_ALARM_EN (1U << 16)
#define RTC_CNTL_TIME_UPDATE (1U << 31)
#define RTC_CNTL_ULP_CP_SLP_TIMER_EN (1U << 31)
#define RTC_CNTL_COCPU_DONE (1U << 25)
#define RTC_CNTL_COCPU_SHUT_RESET_EN (1U << 22)
#define RTC_CNTL_COCPU_SHUT_2_CLK_DIS_MASK (0xFFU << 14)
#define RTC_CNTL_COCPU_SHUT_2_CLK_DIS_HALT (0x3FU << 14)
#define RTC_CNTL_ULP_CP_TIMER_SLP_CYCLE_SHIFT 8
#define RTC_CNTL_ULP_CP_TIMER_SLP_CYCLE_MAX 0xFFFFFFU
// Pin fields of every RTC GPIO register start at this bit.
#define RTC_GPIO_PIN_SHIFT 10

#define PIN_MASK(pin) (1U << ((pin) + RTC_GPIO_PIN_SHIFT))
#define SIGNAL_PINS                                                           \
  (PIN_MASK(PIN_RESET) | PIN_MASK(PIN_DC) | PIN_MASK(PIN_CS) |                \
   PIN_MASK(PIN_SCK) | PIN_MASK(PIN_MOSI))

// Matches the main driver, which gives the panel five seconds to go idle.
#define BUSY_TIMEOUT_MS 5000U
// The panel raises BUSY within microseconds of accepting a refresh.
#define REFRESH_START_TIMEOUT_MS 100U
// Settling time after a reset, before BUSY is meaningful.
#define RESET_SETTLE_MS 10U
// Far enough ahead for the main timer to accept the new alarm.
#define FAILURE_WAKE_DELAY_MS 100U
// Shortest sleep the wake timer is asked for, in slow-clock ticks.
#define MIN_SLEEP_TICKS 16U

// Keeps small helpers out of line: the image must fit RTC slow memory.
#define COMPACT __attribute__((noinline))

#ifdef ULP_CLOCK_HOST_TEST
// Host builds (tools/ulp-clock-test.c) replace the hardware with a simulated
// register file.
uint32_t ulpHostRead(uint32_t address);
void ulpHostWrite(uint32_t address, uint32_t value);
extern UlpClockShared ulpClockShared;
#define REG_READ(address) ulpHostRead(address)
#define REG_WRITE(address, value) ulpHostWrite((address), (value))
#else
// First in the image so the firmware can address it at the buffer start.
__attribute__((section(".shared"), used)) UlpClockShared ulpClockShared;
#define REG_READ(address) (*(volatile uint32_t *)(address))
#define REG_WRITE(address, value)                                             \
  (*(volatile uint32_t *)(address) = (uint32_t)(value))
#endif

static COMPACT uint32_t rtcTicks(void) {
  REG_WRITE(RTC_CNTL_TIME_UPDATE_REG,
            REG_READ(RTC_CNTL_TIME_UPDATE_REG) | RTC_CNTL_TIME_UPDATE);
  return REG_READ(RTC_CNTL_TIME_LOW0_REG);
}

static COMPACT void delayMs(uint32_t ms) {
  const uint32_t ticks = ms * ulpClockShared.ticksPerMs;
  const uint32_t start = rtcTicks();
  while ((uint32_t)(rtcTicks() - start) < ticks) {
  }
}

static inline void pinHigh(uint32_t pin) {
  REG_WRITE(RTC_GPIO_OUT_W1TS_REG, PIN_MASK(pin));
}

static inline void pinLow(uint32_t pin) {
  REG_WRITE(RTC_GPIO_OUT_W1TC_REG, PIN_MASK(pin));
}

static COMPACT void spiByte(uint32_t value) {
  for (uint32_t bit = 0x80U; bit != 0; bit >>= 1) {
    if (value & bit) {
      pinHigh(PIN_MOSI);
    } else {
      pinLow(PIN_MOSI);
    }
    pinHigh(PIN_SCK);
    pinLow(PIN_SCK);
  }
}

static COMPACT void sendCommand(uint32_t command) {
  pinLow(PIN_DC);
  pinLow(PIN_CS);
  spiByte(command);
  pinHigh(PIN_CS);
}

static COMPACT void sendBlock(const uint8_t *bytes, uint32_t length) {
  pinHigh(PIN_DC);
  pinLow(PIN_CS);
  for (uint32_t i = 0; i < length; i++) {
    spiByte(bytes[i]);
  }
  pinHigh(PIN_CS);
}

/// Waits until BUSY reads the given level. Returns zero on timeout.
static COMPACT int waitBusyLevel(uint32_t level, uint32_t timeoutMs) {
  const uint32_t ticks = timeoutMs * ulpClockShared.ticksPerMs;
  const uint32_t start = rtcTicks();
  while (((REG_READ(RTC_GPIO_IN_REG) & PIN_MASK(PIN_BUSY)) != 0) != level) {
    if ((uint32_t)(rtcTicks() - start) >= ticks) {
      return 0;
    }
  }
  return 1;
}

static int waitIdle(void) { return waitBusyLevel(0, BUSY_TIMEOUT_MS); }

/// Waits for a refresh to start and then finish. BUSY is pulled down, so an
/// unresponsive panel reads idle; seeing it rise proves the refresh happened
/// and that power is not cut before it began.
static int waitRefresh(void) {
  return waitBusyLevel(1, REFRESH_START_TIMEOUT_MS) && waitIdle();
}

static void panelPowerOn(void) {
  pinHigh(PIN_RESET);
  pinHigh(PIN_CS);
  pinLow(PIN_DC);
  pinLow(PIN_SCK);
  pinLow(PIN_MOSI);
  REG_WRITE(RTC_GPIO_ENABLE_W1TS_REG, SIGNAL_PINS);
  pinLow(PIN_PANEL_POWER);
  delayMs(50);
}

static void panelPowerOff(void) {
  // Float the signals first so they cannot back-power the unpowered panel.
  REG_WRITE(RTC_GPIO_ENABLE_W1TC_REG, SIGNAL_PINS);
  pinHigh(PIN_PANEL_POWER);
}

/// Register setup as command, data length, data. Together with
/// panelInitPartial() this mirrors
/// epaper_driver_display::EPD_InitColdPartial(); keep them in step.
static const uint8_t kPanelSetup[] = {
    0x01, 3, 0xC7, 0x00, 0x01, // driver output control
    0x11, 1, 0x01,             // data entry mode
    // RAM x window in bytes, y window bottom to top
    0x44, 2, 0x00, (ULP_CLOCK_PANEL_WIDTH - 1) >> 3,
    0x45, 4, ULP_CLOCK_PANEL_HEIGHT - 1, 0x00, 0x00, 0x00,
    0x4E, 1, 0x00,                              // RAM x counter
    0x4F, 2, ULP_CLOCK_PANEL_HEIGHT - 1, 0x00,  // RAM y counter
    0x3C, 1, 0x80,                              // border waveform
    0x18, 1, 0x80,                              // internal temperature sensor
};

static int panelInitPartial(void) {
  const uint8_t *waveform = ulpClockShared.waveform;

  pinHigh(PIN_RESET);
  delayMs(50);
  pinLow(PIN_RESET);
  delayMs(20);
  pinHigh(PIN_RESET);
  delayMs(50);
  if (!waitIdle()) {
    return 0;
  }
  sendCommand(0x12); // software reset
  delayMs(RESET_SETTLE_MS);
  if (!waitIdle()) {
    return 0;
  }

  const uint8_t *step = kPanelSetup;
  while (step < kPanelSetup + sizeof(kPanelSetup)) {
    const uint32_t length = step[1];
    sendCommand(step[0]);
    sendBlock(step + 2, length);
    step += 2 + length;
  }

  sendCommand(0x32); // waveform lookup table
  sendBlock(waveform, 153);
  if (!waitIdle()) {
    return 0;
  }
  sendCommand(0x3F);
  sendBlock(waveform + 153, 1);
  sendCommand(0x03);
  sendBlock(waveform + 154, 1);
  sendCommand(0x04);
  sendBlock(waveform + 155, 3);
  sendCommand(0x2C);
  sendBlock(waveform + 158, 1);
  return 1;
}

static void sendFrame(uint32_t command) {
  sendCommand(command);
  sendBlock(ulpClockShared.frame, ULP_CLOCK_FRAME_BYTES);
}

/// Same sequence the firmware uses for a timer wake: seed both controller
/// planes with the image on the glass, then refresh towards the new one.
static int redraw(uint8_t minute) {
  const uint8_t partialUpdate = 0xCF;
  int ok = 0;
  panelPowerOn();
  if (panelInitPartial()) {
    sendFrame(0x24);
    sendFrame(0x26);
    ulpClockDrawMinute(&ulpClockShared, minute);
    sendFrame(0x24);
    sendCommand(0x22);
    sendBlock(&partialUpdate, 1);
    sendCommand(0x20);
    ok = waitRefresh();
  }
  panelPowerOff();
  return ok;
}

static void stopWakeTimer(void) {
  REG_WRITE(RTC_CNTL_ULP_CP_TIMER_REG,
            REG_READ(RTC_CNTL_ULP_CP_TIMER_REG) &
                ~RTC_CNTL_ULP_CP_SLP_TIMER_EN);
}

/// Moves the main CPU's sleep alarm to right now. It still counts as a timer
/// wake, so the firmware finds the failure and redraws the clock itself.
static void wakeMainCpu(void) {
  const uint32_t low = rtcTicks();
  const uint32_t high = REG_READ(RTC_CNTL_TIME_HIGH0_REG) & 0xFFFFU;
  const uint32_t alarm =
      low + FAILURE_WAKE_DELAY_MS * ulpClockShared.ticksPerMs;
  const uint32_t alarmHigh = (high + (alarm < low ? 1U : 0U)) & 0xFFFFU;
  REG_WRITE(RTC_CNTL_SLP_TIMER0_REG, alarm);
  REG_WRITE(RTC_CNTL_SLP_TIMER1_REG, alarmHigh);
  REG_WRITE(RTC_CNTL_SLP_TIMER1_REG, alarmHigh | RTC_CNTL_MAIN_TIMER_ALARM_EN);
}

/// Asks the wake timer for the next minute boundary. A wake that turns out
/// early is harmless: the program re-arms and halts again.
static void scheduleNextWake(void) {
  const int32_t untilNext = (int32_t)(ulpClockShared.nextTick - rtcTicks());
  uint32_t ticks = untilNext > (int32_t)MIN_SLEEP_TICKS ? (uint32_t)untilNext
                                                        : MIN_SLEEP_TICKS;
  if (ticks > RTC_CNTL_ULP_CP_TIMER_SLP_CYCLE_MAX) {
    ticks = RTC_CNTL_ULP_CP_TIMER_SLP_CYCLE_MAX;
  }
  REG_WRITE(RTC_CNTL_ULP_CP_TIMER_1_REG,
            ticks << RTC_CNTL_ULP_CP_TIMER_SLP_CYCLE_SHIFT);
}

static void tick(void) {
  if (ulpClockShared.remaining == 0 || ulpClockShared.failed) {
    stopWakeTimer();
    return;
  }
  if ((int32_t)(rtcTicks() - ulpClockShared.nextTick) < 0) {
    scheduleNextWake();
    return;
  }

  const uint8_t minute = (uint8_t)((ulpClockShared.minute + 1U) % 60U);
  if (!redraw(minute)) {
    ulpClockShared.failed = 1;
    stopWakeTimer();
    wakeMainCpu();
    return;
  }
  ulpClockShared.minute = minute;
  ulpClockShared.nextTick += ulpClockShared.ticksPerMinute;
  ulpClockShared.done++;
  ulpClockShared.remaining--;
  if (ulpClockShared.remaining == 0) {
    stopWakeTimer();
  } else {
    scheduleNextWake();
  }
}

void ulpClockMain(void) {
  // Leave the monitor state the previous halt requested.
  REG_WRITE(RTC_CNTL_COCPU_CTRL_REG,
            REG_READ(RTC_CNTL_COCPU_CTRL_REG) &
                ~(RTC_CNTL_COCPU_DONE | RTC_CNTL_COCPU_SHUT_RESET_EN));

  // Raise busy before reading stop; the main CPU does the opposite, so at
  // least one side always notices the other and the pins have one owner.
  ulpClockShared.busy = 1;
  if (!ulpClockShared.stop) {
    tick();
  }
  ulpClockShared.busy = 0;

#ifndef ULP_CLOCK_HOST_TEST
  // Halt until the wake timer fires; must be the last thing the program does.
  const uint32_t control = REG_READ(RTC_CNTL_COCPU_CTRL_REG);
  REG_WRITE(RTC_CNTL_COCPU_CTRL_REG,
            (control & ~RTC_CNTL_COCPU_SHUT_2_CLK_DIS_MASK) |
                RTC_CNTL_COCPU_SHUT_2_CLK_DIS_HALT);
  REG_WRITE(RTC_CNTL_COCPU_CTRL_REG,
            REG_READ(RTC_CNTL_COCPU_CTRL_REG) | RTC_CNTL_COCPU_DONE |
                RTC_CNTL_COCPU_SHUT_RESET_EN);
  while (1) {
  }
#endif
}

#ifndef ULP_CLOCK_HOST_TEST
// The coprocessor resets to address 0, where the firmware plants a jump to
// this entry point. The stack pointer is derived PC-relatively.
__asm__(".section .text.entry,\"ax\",@progbits\n"
        ".global ulpClockEntry\n"
        "ulpClockEntry:\n"
        "  lla sp, __stack_top\n"
        "  call ulpClockMain\n"
        "1: j 1b\n");
#endif
