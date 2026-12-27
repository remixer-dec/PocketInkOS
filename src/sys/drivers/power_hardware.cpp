#include "sys/drivers/power_hardware.h"

#include "sys/global.h"
#include "sys/wake_trace.h"

#include <Arduino.h>

#if __has_include(<esp_sleep.h>)
#include <esp_sleep.h>
#define POCKET_INK_HAS_ESP_SLEEP 1
#else
#define POCKET_INK_HAS_ESP_SLEEP 0
#endif

#if __has_include(<esp_system.h>)
#include <esp_system.h>
#define POCKET_INK_HAS_ESP_SYSTEM 1
#else
#define POCKET_INK_HAS_ESP_SYSTEM 0
#endif

#if __has_include(<driver/gpio.h>)
#include <driver/gpio.h>
#define POCKET_INK_HAS_GPIO_DRIVER 1
#else
#define POCKET_INK_HAS_GPIO_DRIVER 0
#endif

#if __has_include(<driver/rtc_io.h>)
#include <driver/rtc_io.h>
#define POCKET_INK_HAS_RTC_IO 1
#else
#define POCKET_INK_HAS_RTC_IO 0
#endif

namespace {

void releaseDigitalHold(int pin) {
#if POCKET_INK_HAS_ESP_SLEEP && POCKET_INK_HAS_GPIO_DRIVER
  gpio_hold_dis(static_cast<gpio_num_t>(pin));
#else
  (void)pin;
#endif
}

void releaseRtcHold(int pin) {
#if POCKET_INK_HAS_ESP_SLEEP && POCKET_INK_HAS_RTC_IO
  rtc_gpio_hold_dis(static_cast<gpio_num_t>(pin));
  rtc_gpio_deinit(static_cast<gpio_num_t>(pin));
#else
  (void)pin;
#endif
}

void holdDigitalOutput(int pin, int level) {
  pinMode(pin, OUTPUT);
  digitalWrite(pin, level);
#if POCKET_INK_HAS_ESP_SLEEP && POCKET_INK_HAS_GPIO_DRIVER
  gpio_hold_en(static_cast<gpio_num_t>(pin));
#endif
}

void holdRtcOutput(int pin, int level) {
  holdDigitalOutput(pin, level);
#if POCKET_INK_HAS_ESP_SLEEP && POCKET_INK_HAS_RTC_IO
  rtc_gpio_init(static_cast<gpio_num_t>(pin));
  rtc_gpio_set_direction(static_cast<gpio_num_t>(pin),
                         RTC_GPIO_MODE_OUTPUT_ONLY);
  rtc_gpio_set_level(static_cast<gpio_num_t>(pin), level);
  rtc_gpio_hold_en(static_cast<gpio_num_t>(pin));
#endif
}

// What happens to the e-paper panel while the main CPU sleeps.
enum class SleepPanel : uint8_t {
  /// Power cut, signals floating.
  Off,
  /// Power kept so the controller retains its image.
  Retained,
  /// Power and signals driven by the ULP coprocessor.
  Coprocessor,
};

const int kPanelSignalPins[] = {EPD_CS_PIN, EPD_DC_PIN,  EPD_RST_PIN,
                                EPD_SCK_PIN, EPD_MOSI_PIN};

/// Moves the panel pins to the RTC domain without holds, so the coprocessor
/// can drive them and their levels survive deep sleep.
void handPanelToCoprocessor() {
#if POCKET_INK_HAS_ESP_SLEEP && POCKET_INK_HAS_RTC_IO
  const gpio_num_t power = static_cast<gpio_num_t>(EPD_PWR_PIN);
  rtc_gpio_init(power);
  rtc_gpio_set_level(power, HIGH);
  rtc_gpio_set_direction(power, RTC_GPIO_MODE_OUTPUT_ONLY);
  for (const int pin : kPanelSignalPins) {
    const gpio_num_t signal = static_cast<gpio_num_t>(pin);
    rtc_gpio_init(signal);
    rtc_gpio_set_direction(signal, RTC_GPIO_MODE_DISABLED);
    rtc_gpio_pullup_dis(signal);
    rtc_gpio_pulldown_dis(signal);
  }
  // Pulled down so the input does not float while the panel is unpowered.
  const gpio_num_t busy = static_cast<gpio_num_t>(EPD_BUSY_PIN);
  rtc_gpio_init(busy);
  rtc_gpio_set_direction(busy, RTC_GPIO_MODE_INPUT_ONLY);
  rtc_gpio_pullup_dis(busy);
  rtc_gpio_pulldown_en(busy);
#endif
}

void parkPoweredDownPeripheralPins(SleepPanel panel) {
  if (panel == SleepPanel::Off) {
    pinMode(EPD_CS_PIN, INPUT);
    pinMode(EPD_DC_PIN, INPUT);
    pinMode(EPD_RST_PIN, INPUT);
    pinMode(EPD_BUSY_PIN, INPUT);
    pinMode(EPD_SCK_PIN, INPUT);
    pinMode(EPD_MOSI_PIN, INPUT);
  }
  pinMode(EPD_TP_INT_PIN, INPUT);
  pinMode(ESP32_I2C_SDA, INPUT);
  pinMode(ESP32_I2C_SCL, INPUT);
  pinMode(SD_MMC_CLK_PIN, INPUT);
  pinMode(SD_MMC_D0_PIN, INPUT);
  pinMode(SD_MMC_CMD_PIN, INPUT);
}

void holdSleepRails(SleepPanel panel) {
  if (panel == SleepPanel::Coprocessor) {
    handPanelToCoprocessor();
  } else {
    holdRtcOutput(EPD_PWR_PIN, panel == SleepPanel::Retained ? LOW : HIGH);
  }
  holdRtcOutput(EPD_TP_RST_PIN, LOW);
  holdDigitalOutput(PA_CTRL_PIN, LOW);
  holdDigitalOutput(AUDIO_PWR_PIN, HIGH);
  parkPoweredDownPeripheralPins(panel);
#if POCKET_INK_HAS_ESP_SLEEP && POCKET_INK_HAS_GPIO_DRIVER
  gpio_deep_sleep_hold_en();
#endif
}

void holdDeepSleepPowerLatch() { holdRtcOutput(BAT_CTRL_PIN, HIGH); }

void releasePowerLatch() {
  digitalWrite(BAT_CTRL_PIN, LOW);
  pinMode(BAT_CTRL_PIN, INPUT);
}

void startDeepSleepWakeOnPowerButton(uint64_t timerWakeupUs = 0) {
  pinMode(PWR_BUTTON_PIN, INPUT_PULLUP);
#if POCKET_INK_HAS_ESP_SLEEP
  esp_sleep_enable_ext0_wakeup(static_cast<gpio_num_t>(PWR_BUTTON_PIN), 0);
  if (timerWakeupUs > 0) {
    if (esp_sleep_enable_timer_wakeup(timerWakeupUs) == ESP_OK) {
      wakeTraceSetSleep(WakeTracePhase::SleepArmed, 3);
    }
  }
  esp_deep_sleep_start();
#else
  (void)timerWakeupUs;
  ESP.restart();
#endif
}

} // namespace

void powerHardwareReleaseHolds() {
#if POCKET_INK_HAS_ESP_SLEEP && POCKET_INK_HAS_GPIO_DRIVER
  gpio_deep_sleep_hold_dis();
#endif
  releaseRtcHold(EPD_PWR_PIN);
  releaseRtcHold(EPD_TP_RST_PIN);
  releaseRtcHold(BAT_CTRL_PIN);
  // The ULP clock leaves these in the RTC domain, also across a restart.
  releaseRtcHold(EPD_BUSY_PIN);
  for (const int pin : kPanelSignalPins) {
    releaseRtcHold(pin);
  }
  releaseDigitalHold(EPD_PWR_PIN);
  releaseDigitalHold(EPD_TP_RST_PIN);
  releaseDigitalHold(BAT_CTRL_PIN);
  releaseDigitalHold(PA_CTRL_PIN);
  releaseDigitalHold(AUDIO_PWR_PIN);
}

void powerHardwarePrepareWakeDefaults() {
  pinMode(EPD_PWR_PIN, OUTPUT);
  digitalWrite(EPD_PWR_PIN, HIGH);
  pinMode(EPD_TP_RST_PIN, OUTPUT);
  digitalWrite(EPD_TP_RST_PIN, LOW);
  pinMode(PA_CTRL_PIN, OUTPUT);
  digitalWrite(PA_CTRL_PIN, LOW);
  pinMode(AUDIO_PWR_PIN, OUTPUT);
  digitalWrite(AUDIO_PWR_PIN, HIGH);
}

void powerHardwareKeepLatchOn() {
  pinMode(BAT_CTRL_PIN, OUTPUT);
  digitalWrite(BAT_CTRL_PIN, HIGH);
}

void powerHardwareReboot() { ESP.restart(); }

void powerHardwareOff() {
  holdSleepRails(SleepPanel::Off);
  releasePowerLatch();
  delay(250);
  startDeepSleepWakeOnPowerButton();
}

void powerHardwareEnterDeepSleep(uint64_t timerWakeupUs,
                                 bool keepEpdPowerOn) {
  powerHardwareKeepLatchOn();
  holdSleepRails(keepEpdPowerOn ? SleepPanel::Retained : SleepPanel::Off);
  holdDeepSleepPowerLatch();
  startDeepSleepWakeOnPowerButton(timerWakeupUs);
}

void powerHardwareEnterUlpDeepSleep(uint64_t (*startCoprocessor)()) {
  powerHardwareKeepLatchOn();
  holdSleepRails(SleepPanel::Coprocessor);
  holdDeepSleepPowerLatch();
#if POCKET_INK_HAS_ESP_SLEEP
  // The coprocessor drives RTC GPIOs, so their domain must stay powered.
  esp_sleep_pd_config(ESP_PD_DOMAIN_RTC_PERIPH, ESP_PD_OPTION_ON);
#endif
  startDeepSleepWakeOnPowerButton(startCoprocessor());
}

bool powerHardwareWokeFromTimer() {
#if POCKET_INK_HAS_ESP_SLEEP
  return esp_sleep_get_wakeup_cause() == ESP_SLEEP_WAKEUP_TIMER;
#else
  return false;
#endif
}

int16_t powerHardwareResetReason() {
#if POCKET_INK_HAS_ESP_SYSTEM
  return static_cast<int16_t>(esp_reset_reason());
#else
  return 0;
#endif
}

int16_t powerHardwareWakeupCause() {
#if POCKET_INK_HAS_ESP_SLEEP
  return static_cast<int16_t>(esp_sleep_get_wakeup_cause());
#else
  return 0;
#endif
}
