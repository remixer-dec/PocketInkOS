#include "sys/services/periodic_wake_service.h"

#ifndef ENABLE_NETWORK_APPS
#define ENABLE_NETWORK_APPS 1
#endif

#include "shell/shell_lockscreen_layout.h"
#include "sys/audio/notification_sound.h"
#include "sys/drivers/epaper_driver_bsp.h"
#include "sys/drivers/pcf85063_clock.h"
#include "sys/drivers/shared_i2c_bus.h"
#include "sys/drivers/ulp_clock.h"
#include "sys/pink_periodic_tasks.h"
#include "sys/services/battery_monitor.h"
#include "sys/services/connectivity_service.h"
#include "sys/services/device_clock.h"
#include "sys/services/lockscreen_content.h"
#include "sys/services/power_control.h"
#include "sys/services/sd_storage.h"
#include "sys/services/system_stage_service.h"
#include "sys/services/time_sync.h"
#include "sys/system_config.h"
#include "sys/wake_trace.h"

#include <Arduino.h>

extern "C" bool setCpuFrequencyMhz(uint32_t cpu_freq_mhz);

namespace {

constexpr uint16_t kWakeCpuMhz = 80;
constexpr unsigned long kWifiConnectTimeoutMaxMs = 16000;
constexpr bool kRetainEpdPower = false;
// The ULP clock runs on the uncalibrated RTC oscillator and only redraws the
// minute digits, so the main CPU resyncs on every half hour at the latest.
constexpr int64_t kUlpResyncMinutes = 30;

PeriodicDisplayMode maximumDisplayMode(PeriodicDisplayMode a,
                                       PeriodicDisplayMode b) {
  return static_cast<uint8_t>(a) >= static_cast<uint8_t>(b) ? a : b;
}

} // namespace

PeriodicWakeService::PeriodicWakeService(AppDisplay &nextDisplay,
                                         SystemStageService &nextSystemStage,
                                         const PeriodicWakeHooks &nextHooks)
    : display(nextDisplay), systemStage(nextSystemStage), hooks(nextHooks) {}

void PeriodicWakeService::registerSystemTasks(uint8_t timeSyncIntervalHours) {
  periodicSystemTasksReset();
#if ENABLE_NETWORK_APPS
  static const PeriodicSystemTaskDefinition timeSyncTasks[] = {
      {"system.time_sync",
       {1U * 60U, PeriodicWakeLevel::Network, PeriodicDisplayMode::None},
       runTimeSync},
      {"system.time_sync",
       {3U * 60U, PeriodicWakeLevel::Network, PeriodicDisplayMode::None},
       runTimeSync},
      {"system.time_sync",
       {6U * 60U, PeriodicWakeLevel::Network, PeriodicDisplayMode::None},
       runTimeSync},
      {"system.time_sync",
       {12U * 60U, PeriodicWakeLevel::Network, PeriodicDisplayMode::None},
       runTimeSync},
      {"system.time_sync",
       {24U * 60U, PeriodicWakeLevel::Network, PeriodicDisplayMode::None},
       runTimeSync},
  };
  if (timeSyncIntervalHours != 0) {
    size_t index = 4;
    if (timeSyncIntervalHours == 1) {
      index = 0;
    } else if (timeSyncIntervalHours == 3) {
      index = 1;
    } else if (timeSyncIntervalHours == 6) {
      index = 2;
    } else if (timeSyncIntervalHours == 12) {
      index = 3;
    }
    periodicSystemTaskRegister(timeSyncTasks[index]);
  }
#else
  (void)timeSyncIntervalHours;
#endif
}

PeriodicTaskAction
PeriodicWakeService::runTimeSync(const PeriodicTaskContext &context) {
#if ENABLE_NETWORK_APPS
  if (context.wifiPreferred && context.wifiConnected) {
    timeSync.reset();
    timeSync.update(true);
  }
#else
  (void)context;
#endif
  return PeriodicTaskAction::Complete;
}

uint16_t PeriodicWakeService::wakeIntervalSeconds(bool clockSet,
                                                  int64_t localUnix) {
  if (!clockSet) {
    return 60;
  }
  const int second = static_cast<int>((localUnix % 60 + 60) % 60);
  return second == 0 ? 60 : static_cast<uint16_t>(60 - second);
}

uint64_t PeriodicWakeService::wakeIntervalUs(uint16_t intervalSeconds) {
  return static_cast<uint64_t>(intervalSeconds) * 1000ULL * 1000ULL;
}

bool PeriodicWakeService::syncClockFromRtc(int32_t utcOffsetSeconds) {
  wakeTraceSetRtcReadStarted();
#if ENABLE_RTC_CLOCK
  // Touch and RTC share I2C. Release touch reset while reading, then isolate it.
  pinMode(EPD_TP_RST_PIN, OUTPUT);
  digitalWrite(EPD_TP_RST_PIN, HIGH);
  delay(5);
  sharedI2cBegin();
  rtcClock.begin();
  int64_t localUnix = 0;
  const bool updated = rtcClock.readLocalUnix(localUnix);
  wakeTraceSetRtcRead(updated, localUnix);
  if (updated) {
    deviceClock.restoreLocalUnix(localUnix, utcOffsetSeconds);
  }
  digitalWrite(EPD_TP_RST_PIN, LOW);
  return updated;
#else
  (void)utcOffsetSeconds;
  wakeTraceSetRtcRead(false, 0);
  return false;
#endif
}

bool PeriodicWakeService::waitForRtcMinuteChangeIfNeeded() {
  int64_t localUnix = 0;
  uint16_t millisIntoSecond = 0;
  if (!deviceClock.snapshotLocalUnixMillis(localUnix, millisIntoSecond)) {
    return false;
  }

  const int second = static_cast<int>((localUnix % 60 + 60) % 60);
  (void)millisIntoSecond;
  if (second != 59) {
    return false;
  }

  const int64_t previousMinute = localUnix / 60;
  const unsigned long startedAt = millis();
  while (millis() - startedAt < 1500) {
    delay(25);
    if (!syncClockFromRtc(deviceClock.utcOffsetSeconds())) {
      continue;
    }
    int64_t refreshedUnix = 0;
    if (deviceClock.snapshotLocalUnix(refreshedUnix) &&
        refreshedUnix / 60 != previousMinute) {
      return true;
    }
  }
  return false;
}

void PeriodicWakeService::initializeNetworkStage(bool wifiPreferred) {
  setCpuFrequencyMhz(PERIODIC_WIFI_CPU_MHZ);
  if (!wifiPreferred) {
    return;
  }
  wifiTurnOn();
  const unsigned long startedAt = millis();
  while (wifiConnectionInProgress() && !wifiIsConnected() &&
         millis() - startedAt < kWifiConnectTimeoutMaxMs) {
    wifiUpdate();
    delay(25);
  }
}

void PeriodicWakeService::seedSleepClockPreviousFrame(
    const SleepClockSnapshot &sleepClock) {
  if (sleepClock.clockSet) {
    deviceClock.restoreLocalUnix(sleepClock.localUnix,
                                 sleepClock.utcOffsetSeconds,
                                 sleepClock.timeEstimated);
  }

  display.lock();
  display.clear();
  char timeText[16];
  char dateText[16];
  deviceClock.formatTime(timeText, sizeof(timeText), sleepClock.timeFormat);
  deviceClock.formatDate(dateText, sizeof(dateText), sleepClock.dateFormat);
  drawLockscreenClockScreen(display, timeText, dateText,
                            sleepClock.timeEstimated);
  display.seedPartialBothImages();
  display.unlock();
}

void PeriodicWakeService::initializeDisplay(
    PeriodicDisplayMode mode, const SleepClockSnapshot &sleepClock) {
  if (mode == PeriodicDisplayMode::None ||
      static_cast<uint8_t>(initializedDisplay) >= static_cast<uint8_t>(mode)) {
    return;
  }
  wakeTraceSetDisplay(WakeTracePhase::DisplayInitializing, 1);
  if (mode == PeriodicDisplayMode::Full || !sleepClock.previousFrameValid) {
    display.begin();
    initializedDisplay = PeriodicDisplayMode::Full;
    wakeTraceSetDisplay(WakeTracePhase::DisplayReady, 2);
    return;
  }
  if (kRetainEpdPower) {
    display.beginRetainedPartial();
  } else {
    display.beginColdPartial();
    seedSleepClockPreviousFrame(sleepClock);
  }
  initializedDisplay = PeriodicDisplayMode::Partial;
  wakeTraceSetDisplay(WakeTracePhase::DisplayReady, 2);
}

void PeriodicWakeService::flushDisplay(PeriodicDisplayMode mode) {
  if (mode == PeriodicDisplayMode::None) {
    return;
  }
  wakeTraceSetDisplay(WakeTracePhase::DisplayFlushing, 3);
  display.lock();
  if (initializedDisplay == PeriodicDisplayMode::Full) {
    display.flush();
  } else {
    display.flushPartial();
  }
  display.unlock();
  wakeTraceSetDisplay(WakeTracePhase::DisplayFlushed, 4);
}

void PeriodicWakeService::renderSleepClockScreen(
    bool partialUpdate, ConfigTimeFormat timeFormat,
    ConfigDateFormat dateFormat, bool timeEstimated) {
  char timeText[16];
  char dateText[16];
  deviceClock.formatTime(timeText, sizeof(timeText), timeFormat);
  deviceClock.formatDate(dateText, sizeof(dateText), dateFormat);

  display.lock();
  display.clear();
  drawLockscreenClockScreen(display, timeText, dateText, timeEstimated);
  int64_t renderedLocalUnix = 0;
  deviceClock.snapshotLocalUnix(renderedLocalUnix);
  wakeTraceSetDisplay(WakeTracePhase::DisplayFlushing, 3,
                      renderedLocalUnix);
  if (partialUpdate) {
    display.flushPartial();
  } else {
    display.flush();
  }
  display.unlock();
  wakeTraceSetDisplay(WakeTracePhase::DisplayFlushed, 4,
                      renderedLocalUnix);
}

void PeriodicWakeService::prepareForPowerTransition() {
  if (hooks.prepareForPowerTransition != nullptr) {
    hooks.prepareForPowerTransition();
  }
}

void PeriodicWakeService::enterSleepClockDeepSleep() {
  int64_t localUnix = 0;
  const bool clockSet = deviceClock.snapshotLocalUnix(localUnix);
  const bool timeEstimated = deviceClock.isEstimated();
  wakeTraceBeginSleepSession(localUnix);
  const PeriodicWakePolicy policy =
      periodicPolicyFromConfig(currentSystemConfig());
  PinkPeriodicPlan pinkPlan;
  if (policy.minIntervalMinutes != 0 && sdStorageMounted()) {
    pinkPlan = pinkPeriodicPlan(localUnix / 60, localUnix / 60,
                                policy.minIntervalMinutes);
  }
  periodicRetainedPrepareForSleep(policy, wifiIsOn(), pinkPlan.anyRegistered,
                                  pinkPlan.nextDueMinute);
  const uint16_t intervalSeconds = wakeIntervalSeconds(clockSet, localUnix);
  const ConfigTimeFormat timeFormat = currentSystemConfig().time.timeFormat;
  const ConfigDateFormat dateFormat = currentSystemConfig().time.dateFormat;
  lockscreenContentPrepareForSleep();
  sleepClockContextStart(clockSet, timeEstimated, localUnix,
                         deviceClock.utcOffsetSeconds(), intervalSeconds,
                         timeFormat, dateFormat);
  wakeTraceSetSleep(WakeTracePhase::ContextStored, 1);
  renderSleepClockScreen(false, timeFormat, dateFormat, timeEstimated);
  // The ULP clock is armed by the first timer wake, never here: periodic hooks
  // must refresh the lockscreen content before it is frozen for longer.
  wakeTraceSetSleep(WakeTracePhase::PreparingSleep, 2);
  prepareForPowerTransition();
  enterDeepSleep(wakeIntervalUs(intervalSeconds), kRetainEpdPower);
  rebootDevice();
}

bool PeriodicWakeService::armUlpClock(ConfigTimeFormat timeFormat,
                                      int64_t &localUnix,
                                      uint16_t &wakeSeconds) {
  const uint16_t updateLimit = ulpClockUpdateLimit();
  int64_t nowUnix = 0;
  uint16_t millisIntoSecond = 0;
  if (updateLimit == 0 ||
      !deviceClock.snapshotLocalUnixMillis(nowUnix, millisIntoSecond) ||
      nowUnix < 0) {
    return false;
  }
  const int64_t shownMinute = nowUnix / 60;

  // The main CPU must be back for the first minute anything but the two
  // minute digits changes: a due task, or the next resync boundary.
  int64_t wakeMinute =
      (shownMinute / kUlpResyncMinutes + 1) * kUlpResyncMinutes;
  PeriodicRetainedSnapshot retained;
  if (periodicRetainedLoad(retained)) {
    registerSystemTasks(retained.policy.timeSyncIntervalHours);
    const int64_t taskMinute =
        periodicNextRegisteredDueMinute(shownMinute, retained.policy);
    if (taskMinute >= 0 && taskMinute < wakeMinute) {
      wakeMinute = taskMinute;
    }
    if (retained.policy.minIntervalMinutes != 0 && retained.pinkRegistered &&
        retained.pinkNextDueMinute >= 0 &&
        retained.pinkNextDueMinute < wakeMinute) {
      wakeMinute = retained.pinkNextDueMinute;
    }
  }
  int64_t updates = wakeMinute - shownMinute - 1;
  if (updates > updateLimit) {
    updates = updateLimit;
    wakeMinute = shownMinute + updates + 1;
  }
  if (updates < 1) {
    return false;
  }

  UlpClockRequest request;
  char timeText[16];
  deviceClock.formatTime(timeText, sizeof(timeText), timeFormat);
  const int32_t msIntoMinute =
      static_cast<int32_t>(nowUnix % 60) * 1000 + millisIntoSecond;
  request.shownMinute = static_cast<uint8_t>(shownMinute % 60);
  request.updates = static_cast<uint16_t>(updates);
  request.msUntilNextMinute = 60000 - msIntoMinute;
  request.msUntilMainWake = static_cast<uint32_t>(
      (wakeMinute - shownMinute) * 60000 - msIntoMinute);

  display.lock();
  const bool armed =
      lockscreenClockMinuteDigits(display, timeText, request.digits) &&
      ulpClockPrepare(request, display.framebufferData(),
                      display.framebufferSize(), WF_PARTIAL_1IN54_0);
  display.unlock();
  if (!armed) {
    return false;
  }
  localUnix = nowUnix;
  wakeSeconds = static_cast<uint16_t>((request.msUntilMainWake + 999U) / 1000U);
  return true;
}

bool PeriodicWakeService::handleTimerWake() {
  // Collected on every boot so a span cut short by a button is also closed.
  const UlpClockReport ulpClock =
      ulpClockTakeReport(deepSleepWokeFromTimer());
  SleepClockSnapshot sleepClock;
  if (!deepSleepWokeFromTimer()) {
    return false;
  }
  if (!sleepClockContextLoad(sleepClock)) {
    wakeTraceSetContext(false, 0);
    return false;
  }
  wakeTraceSetContext(true, sleepClock.localUnix);
  int64_t estimatedWakeUnix =
      sleepClock.localUnix + sleepClock.wakeIntervalSeconds;
  if (ulpClock.armed) {
    if (!ulpClock.frameKnown) {
      // A failed redraw wakes the main CPU early, in the minute it was for.
      estimatedWakeUnix =
          (sleepClock.localUnix / 60 + ulpClock.updatesDone + 1) * 60;
    }
    // From here on the context describes the frame the coprocessor left on
    // the panel, which is what the partial refresh must be seeded with.
    sleepClock.localUnix += 60LL * ulpClock.updatesDone;
    sleepClock.previousFrameValid =
        sleepClock.previousFrameValid && ulpClock.frameKnown;
  }

  setCpuFrequencyMhz(kWakeCpuMhz);
  disableWirelessForSleep();

  // Seeding reconstructs the prior frame through DeviceClock. Do it before
  // loading this wake's authoritative time so it cannot overwrite the new one.
  initializeDisplay(PeriodicDisplayMode::Partial, sleepClock);

  bool clockSet = syncClockFromRtc(sleepClock.utcOffsetSeconds);
  if (!clockSet && sleepClock.clockSet) {
    deviceClock.restoreLocalUnix(estimatedWakeUnix,
                                 sleepClock.utcOffsetSeconds, true);
    clockSet = true;
  }
  if (waitForRtcMinuteChangeIfNeeded()) {
    clockSet = true;
  }

  int64_t localUnix = 0;
  if (!deviceClock.snapshotLocalUnix(localUnix)) {
    clockSet = false;
  }
  wakeTraceSetClockAdvanced(localUnix);

  PeriodicRetainedSnapshot retained;
  if (!periodicRetainedLoad(retained)) {
    retained.policy = periodicPolicyFromConfig(currentSystemConfig());
  }
  registerSystemTasks(retained.policy.timeSyncIntervalHours);

  const int64_t localMinute = localUnix / 60;
  const bool dispatchClaimed =
      clockSet && periodicRetainedClaimDispatchMinute(localMinute);
  wakeTraceSetDispatch(WakeTracePhase::RetainedClaim, 1);

  wakeTraceSetDispatch(WakeTracePhase::BatteryReading, 2);
  batteryMonitor.refresh();
  wakeTraceSetDispatch(WakeTracePhase::BatteryReady, 2);
  if (hooks.batteryCutoffReached != nullptr &&
      hooks.batteryCutoffReached()) {
    initializeDisplay(PeriodicDisplayMode::Partial, sleepClock);
    if (hooks.shutdownForLowBattery != nullptr) {
      hooks.shutdownForLowBattery();
    }
    return true;
  }
  const BatterySnapshot &batteryAtWake = batteryMonitor.snapshot();
  const bool lowBattery =
      batteryAtWake.valid &&
      batteryAtWake.percentage <= PERIODIC_LOW_BATTERY_PERCENT;
  const bool tasksSuppressed =
      retained.policy.disableOnLowBattery && lowBattery;
  PeriodicWakeSession session(localUnix, retained.lastDispatchMinute, clockSet,
                              retained.policy, retained.wifiPreferred,
                              lowBattery);
  bool wakeDevice = false;
  bool keepPeriodicDisplay = false;

  if (dispatchClaimed && !tasksSuppressed && session.hasPendingTasks() &&
      session.nextWakeLevel() == PeriodicWakeLevel::Basic) {
    wakeTraceSetDispatch(WakeTracePhase::BasicProfiledDispatch, 3);
    const PeriodicDisplayMode mode =
        session.displayModeFor(PeriodicWakeLevel::Basic);
    initializeDisplay(mode, sleepClock);
    session.dispatch(PeriodicWakeLevel::Basic,
                     mode == PeriodicDisplayMode::None ? nullptr : &display,
                     false);
    const PeriodicDisplayMode update = session.takeDisplayUpdate();
    flushDisplay(update);
    keepPeriodicDisplay = update != PeriodicDisplayMode::None;
  }

  const bool retainedPinkDue =
      retained.policy.minIntervalMinutes != 0 && dispatchClaimed &&
      !tasksSuppressed && retained.pinkRegistered &&
      retained.pinkNextDueMinute >= 0 &&
      localMinute >= retained.pinkNextDueMinute;
  if (dispatchClaimed && !tasksSuppressed &&
      (session.hasPendingTasks() || retainedPinkDue)) {
    wakeTraceSetDispatch(WakeTracePhase::SystemDispatch, 4);
    systemStage.initialize();
    PeriodicWakePolicy activePolicy =
        periodicPolicyFromConfig(currentSystemConfig());
    setCpuFrequencyMhz(PERIODIC_TASK_CPU_MHZ);

    PinkPeriodicPlan pinkPlan;
    const int64_t pinkPreviousMinute =
        retained.pinkNextDueMinute >= 0 ? retained.pinkNextDueMinute - 1
                                        : retained.lastDispatchMinute;
    if (sdStorageMounted()) {
      pinkPlan = pinkPeriodicPlan(
          localMinute, pinkPreviousMinute, activePolicy.minIntervalMinutes);
    } else if (retained.pinkRegistered) {
      // A removed card is silent and retried infrequently, not every minute.
      pinkPlan.anyRegistered = true;
      pinkPlan.nextDueMinute = localMinute + 60;
    }
    periodicRetainedUpdate(activePolicy, pinkPlan.anyRegistered,
                           pinkPlan.nextDueMinute);

    PeriodicDisplayMode systemDisplay = PeriodicDisplayMode::None;
    if (session.hasPendingTasks() &&
        session.nextWakeLevel() == PeriodicWakeLevel::System) {
      systemDisplay = session.displayModeFor(PeriodicWakeLevel::System);
    }
    if (pinkPlan.dueAtSystem) {
      systemDisplay =
          maximumDisplayMode(systemDisplay, pinkPlan.systemDisplayMode);
    }
    initializeDisplay(systemDisplay, sleepClock);

    if (session.hasPendingTasks() &&
        session.nextWakeLevel() == PeriodicWakeLevel::System) {
      session.dispatch(PeriodicWakeLevel::System,
                       systemDisplay == PeriodicDisplayMode::None
                           ? nullptr
                           : &display,
                       false);
      const PeriodicDisplayMode update = session.takeDisplayUpdate();
      flushDisplay(update);
      keepPeriodicDisplay =
          keepPeriodicDisplay || update != PeriodicDisplayMode::None;
    }
    if (pinkPlan.dueAtSystem) {
      const PinkPeriodicRunResult result = pinkRunDuePeriodic(
          localUnix, pinkPreviousMinute, activePolicy.minIntervalMinutes,
          PeriodicWakeLevel::System,
          systemDisplay == PeriodicDisplayMode::None ? nullptr : &display);
      if (result.displayUpdated) {
        flushDisplay(pinkPlan.systemDisplayMode);
        keepPeriodicDisplay = true;
      }
      wakeDevice = wakeDevice || result.wakeDevice;
      if (result.wakeAppId[0] != '\0') {
        periodicRetainedRememberWakeApp(result.wakeAppId);
      }
    }

    const bool networkDue =
        (session.hasPendingTasks() &&
         session.nextWakeLevel() == PeriodicWakeLevel::Network) ||
        pinkPlan.dueAtNetwork;
    if (networkDue) {
      wakeTraceSetDispatch(WakeTracePhase::NetworkDispatch, 5);
      initializeNetworkStage(retained.wifiPreferred);
      PeriodicDisplayMode networkDisplay = PeriodicDisplayMode::None;
      if (session.hasPendingTasks() &&
          session.nextWakeLevel() == PeriodicWakeLevel::Network) {
        networkDisplay = session.displayModeFor(PeriodicWakeLevel::Network);
      }
      if (pinkPlan.dueAtNetwork) {
        networkDisplay =
            maximumDisplayMode(networkDisplay, pinkPlan.networkDisplayMode);
      }
      initializeDisplay(networkDisplay, sleepClock);

      if (session.hasPendingTasks() &&
          session.nextWakeLevel() == PeriodicWakeLevel::Network) {
        session.dispatch(PeriodicWakeLevel::Network,
                         networkDisplay == PeriodicDisplayMode::None
                             ? nullptr
                             : &display,
                         wifiIsConnected());
        const PeriodicDisplayMode update = session.takeDisplayUpdate();
        flushDisplay(update);
        keepPeriodicDisplay =
            keepPeriodicDisplay || update != PeriodicDisplayMode::None;
      }
      if (pinkPlan.dueAtNetwork) {
        const PinkPeriodicRunResult result = pinkRunDuePeriodic(
            localUnix, pinkPreviousMinute, activePolicy.minIntervalMinutes,
            PeriodicWakeLevel::Network,
            networkDisplay == PeriodicDisplayMode::None ? nullptr : &display);
        if (result.displayUpdated) {
          flushDisplay(pinkPlan.networkDisplayMode);
          keepPeriodicDisplay = true;
        }
        wakeDevice = wakeDevice || result.wakeDevice;
        if (result.wakeAppId[0] != '\0') {
          periodicRetainedRememberWakeApp(result.wakeAppId);
        }
      }
    }

    if (sdStorageMounted()) {
      pinkPlan = pinkPeriodicPlan(
          localMinute, localMinute, activePolicy.minIntervalMinutes);
      periodicRetainedUpdate(activePolicy, pinkPlan.anyRegistered,
                             pinkPlan.nextDueMinute);
    }
  }

  wakeDevice = wakeDevice || session.shouldWakeDevice();
  if (lockscreenContentTakeRedrawRequest()) {
    keepPeriodicDisplay = false;
  }
  if (hooks.batteryCutoffReached != nullptr &&
      hooks.batteryCutoffReached()) {
    initializeDisplay(PeriodicDisplayMode::Partial, sleepClock);
    if (hooks.shutdownForLowBattery != nullptr) {
      hooks.shutdownForLowBattery();
    }
    return true;
  }
  ConfigNotificationRingtone ringtone = CONFIG_NOTIFICATION_CHIME;
  if (lockscreenNotificationTakeSoundRequest(ringtone)) {
    playNotificationSound(ringtone);
  }
  if (wakeDevice) {
    return false;
  }
  return finishTimerWake(sleepClock, clockSet, localUnix,
                         keepPeriodicDisplay);
}

bool PeriodicWakeService::finishTimerWake(
    const SleepClockSnapshot &sleepClock, bool clockSet, int64_t localUnix,
    bool keepPeriodicDisplay) {
  const bool timeEstimated = deviceClock.isEstimated();

  if (!keepPeriodicDisplay) {
    initializeDisplay(PeriodicDisplayMode::Partial, sleepClock);
    renderSleepClockScreen(
        initializedDisplay == PeriodicDisplayMode::Partial,
        sleepClock.timeFormat, sleepClock.dateFormat, timeEstimated);
  }

  if (!deviceClock.snapshotLocalUnix(localUnix)) {
    clockSet = false;
  }
  uint16_t intervalSeconds = wakeIntervalSeconds(clockSet, localUnix);
  // Only a lockscreen frame can be continued by the coprocessor.
  const bool ulpClockArmed =
      clockSet && !keepPeriodicDisplay &&
      armUlpClock(sleepClock.timeFormat, localUnix, intervalSeconds);
  sleepClockContextUpdate(clockSet, timeEstimated, localUnix,
                          deviceClock.utcOffsetSeconds(), intervalSeconds,
                          sleepClock.timeFormat, sleepClock.dateFormat,
                          !keepPeriodicDisplay);
  wakeTraceSetSleep(WakeTracePhase::ContextStored, 1);
  wakeTraceSetSleep(WakeTracePhase::PreparingSleep, 2);
  prepareForPowerTransition();
  if (ulpClockArmed) {
    enterUlpClockDeepSleep();
  } else {
    enterDeepSleep(wakeIntervalUs(intervalSeconds), kRetainEpdPower);
  }
  rebootDevice();
  return true;
}

bool PeriodicWakeService::displayInitialized() const {
  return initializedDisplay != PeriodicDisplayMode::None;
}
