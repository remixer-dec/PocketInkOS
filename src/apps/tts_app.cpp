#include "apps/tts_app.h"

#include "sys/services/lockscreen_guard.h"
#include "sys/services/sd_storage.h"
#include "ui/ui_helpers.h"

#include <Arduino.h>
#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#if __has_include(<esp_rom_sys.h>)
#include <esp_rom_sys.h>
#define TTS_APP_HAS_ROM_PRINTF 1
#else
#define TTS_APP_HAS_ROM_PRINTF 0
#endif

namespace {

const UiRect kInputButton = {8, 148, 58, 24};
const UiRect kSpeakButton = {72, 148, 58, 24};
const UiRect kPlaybackButton = {136, 148, 56, 24};
const UiRect kTextBox = {8, 38, 184, 70};
const UiRect kBackendButton = {8, 124, 58, 20};
const UiRect kParameterButton = {72, 124, 58, 20};
const UiRect kModelButton = {136, 124, 56, 20};
const UiRect kTestButton = {150, 4, 44, 18};
const int8_t kInputButtonId = 0;
const int8_t kSpeakButtonId = 1;
const int8_t kPlaybackButtonId = 2;
const int8_t kBackendButtonId = 3;
const int8_t kParameterButtonId = 4;
const int8_t kModelButtonId = 5;
const int8_t kTestButtonId = 6;

// Tapping the text box cycles these, so models can be compared without typing.
// Each covers a different frontend case and stays under MAX_TEXT_LENGTH.
const char *const kSamplePhrases[] = {
    "Hello world.",
    "The quick brown fox jumps over the lazy dog.",
    "Could you bring the smaller suitcase downstairs?",
    "First, close the window; second, turn off the lamp; finally, lock the door.",
    "I can't believe it's already 3:30, and we haven't eaten yet!",
    "The package weighs 12.6 kilograms and arrived on July 21st.",
    "Dr. Smith moved to the U.S. in 2019. She still misses London.",
    "Wait... did you hear that? It sounds like rain on the roof.",
};
const uint8_t kSamplePhraseCount = sizeof(kSamplePhrases) / sizeof(kSamplePhrases[0]);
const uint32_t kTaskStackBytes = 16384;
const UBaseType_t kTaskPriority = 1;
const BaseType_t kTaskCore = 1;
const bool kAutoPlaybackAfterSynthesis = true;
const uint32_t kPlaybackRetryMs = 200;

void ttsAppLog(const char *format, ...) {
  char line[192];
  va_list args;
  va_start(args, format);
  vsnprintf(line, sizeof(line), format, args);
  va_end(args);
#if TTS_APP_HAS_ROM_PRINTF
  esp_rom_printf("%s", line);
#else
  Serial.print(line);
#endif
}

unsigned currentTaskStackHighWaterMark() {
#if defined(INCLUDE_uxTaskGetStackHighWaterMark) && INCLUDE_uxTaskGetStackHighWaterMark
  return static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr));
#else
  return 0;
#endif
}

const char *stateName(TtsApp::State state) {
  switch (state) {
  case TtsApp::State::Idle:
    return "idle";
  case TtsApp::State::Synthesizing:
    return "synth";
  case TtsApp::State::Ready:
    return "ready";
  case TtsApp::State::Playing:
    return "playing";
  case TtsApp::State::Error:
    return "error";
  }
  return "?";
}

void drawCentered(Adafruit_GFX &gfx, const char *text, int y, uint8_t size) {
  int16_t x1;
  int16_t y1;
  uint16_t w;
  uint16_t h;
  gfx.setTextSize(size);
  gfx.getTextBounds(text, 0, y, &x1, &y1, &w, &h);
  gfx.setCursor((200 - static_cast<int>(w)) / 2 - x1, y);
  gfx.print(text);
}

void drawWrappedPreview(Adafruit_GFX &gfx, const String &text) {
  gfx.drawRect(kTextBox.x, kTextBox.y, kTextBox.w, kTextBox.h, 1);
  gfx.setTextSize(1);
  gfx.setTextColor(1);
  const char *raw = text.c_str();
  if (raw[0] == '\0') {
    gfx.setCursor(kTextBox.x + 8, kTextBox.y + 28);
    gfx.print("Tap here for a sample phrase");
    return;
  }

  char line[28] = {};
  size_t lineLen = 0;
  int y = kTextBox.y + 8;
  for (size_t i = 0; raw[i] != '\0' && y < kTextBox.y + kTextBox.h - 6; i++) {
    char c = raw[i];
    if (c == '\n') {
      line[lineLen] = '\0';
      gfx.setCursor(kTextBox.x + 6, y);
      gfx.print(line);
      lineLen = 0;
      y += 11;
      continue;
    }
    if (lineLen + 1 >= sizeof(line)) {
      line[lineLen] = '\0';
      gfx.setCursor(kTextBox.x + 6, y);
      gfx.print(line);
      lineLen = 0;
      y += 11;
    }
    line[lineLen++] = c;
  }
  if (lineLen > 0 && y < kTextBox.y + kTextBox.h) {
    line[lineLen] = '\0';
    gfx.setCursor(kTextBox.x + 6, y);
    gfx.print(line);
  }
}

} // namespace

void TtsApp::reset() {
  ttsAppLog("[tts-app] reset running=%u state=%s\n", taskRunning ? 1U : 0U,
            stateName(state));
  stopAudio();
  if (taskRunning) {
    cancelRequested = true;
    state = State::Synthesizing;
    setStatus("Cancelling...");
    return;
  }
  if (benchmark.running()) {
    benchmark.cancel();
    return;
  }
  cancelRequested = false;
  inputText = "hey";
  phraseIndex = 0;
  numberText = "";
  keyboardOpen = false;
  keyboardMode = KEYBOARD_T9;
  press.clear();
  state = State::Idle;
  setStatus("Enter text");
  closeKeyboard();
  refreshVoiceCatalog();
  if (!taskRunning) {
    pcm.clear();
  }
  taskDone = false;
}

void TtsApp::draw(Adafruit_GFX &gfx) {
  if (keyboardOpen) {
    drawKeyboard(gfx);
    return;
  }
  drawMain(gfx);
}

bool TtsApp::update() {
  bool dirty = press.update();
  if (keyboardOpen && keyboardMode == KEYBOARD_T9 && inputKeyboard.update()) {
    dirty = true;
  }
  if (taskDone) {
    taskDone = false;
    finishSynthesis();
    dirty = true;
  }
  if (tts::kBenchmarkEnabled && benchmarkShown) {
    char line[sizeof(status)];
    benchmark.status(line, sizeof(line));
    if (strcmp(line, status) != 0) {
      setStatus(line);
      dirty = true;
    }
    benchmarkShown = benchmark.running();
  }
  // Streaming models start playing the first sentence while the rest of the
  // text is still being synthesized.
  if (kAutoPlaybackAfterSynthesis && state == State::Synthesizing &&
      taskRunning && !cancelRequested &&
      tts::modelStreamsPcm(modelVersion) && pcm.frameCount() > 0 &&
      static_cast<int32_t>(millis() - playbackRetryAt) >= 0) {
    startPlayback();
    dirty = true;
  }
  if (state == State::Playing) {
    char error[32];
    if (!renderer.pump(error, sizeof(error)) || renderer.finished()) {
      ttsAppLog("[tts-app] playback finished peak=%u chunks=%lu\n",
                static_cast<unsigned>(renderer.lastPeak()),
                static_cast<unsigned long>(renderer.chunksWritten()));
      renderer.stop();
      state = State::Ready;
      setStatus("Ready");
      dirty = true;
    }
  }
  return dirty;
}

bool TtsApp::handleTouch(const TouchPoint &point) {
  if (keyboardOpen) {
    return handleKeyboardTouch(point);
  }
  if (tts::kBenchmarkEnabled && uiTouchContains(kTestButton, point)) {
    press.press(kTestButtonId);
    if (benchmark.running()) {
      benchmark.cancel();
    } else {
      startBenchmark();
    }
    return true;
  }
  if (benchmark.running()) {
    return false;
  }
  if (uiTouchContains(kInputButton, point)) {
    press.press(kInputButtonId);
    openKeyboard();
    return true;
  }
  if (uiTouchContains(kTextBox, point)) {
    nextSamplePhrase();
    return true;
  }
  if (uiTouchContains(kBackendButton, point)) {
    press.press(kBackendButtonId);
    if (tts::modelSupportsVocoderBackend(modelVersion)) {
      toggleVocoderBackend();
    } else {
      cycleVoice();
    }
    return true;
  }
  if (uiTouchContains(kParameterButton, point)) {
    press.press(kParameterButtonId);
    openNumberKeyboard(
        vocoderBackend == VocoderBackend::GriffinLim
            ? NumericSetting::GriffinLimIterations
            : NumericSetting::PackedQuantTimeTile);
    return true;
  }
  if (uiTouchContains(kModelButton, point)) {
    press.press(kModelButtonId);
    toggleModelVersion();
    return true;
  }
  if (uiTouchContains(kSpeakButton, point)) {
    press.press(kSpeakButtonId);
    return startSynthesis();
  }
  if (uiTouchContains(kPlaybackButton, point)) {
    press.press(kPlaybackButtonId);
    if (state == State::Playing) {
      stopPlayback();
      return true;
    }
    if (pcm.frameCount() > 0) {
      return startPlayback();
    }
    return true;
  }
  return false;
}

bool TtsApp::handleMenuButton() {
  if (!keyboardOpen) {
    return false;
  }
  if (keyboardMode == KEYBOARD_NUMBERS) {
    return true;
  }
  if (keyboardMode == KEYBOARD_QWERTY_ZOOM) {
    zoomKeyboard.toggleCaps();
  } else {
    inputKeyboard.toggleCaps();
  }
  return true;
}

bool TtsApp::handleMenuDoubleButton() {
  if (!keyboardOpen) {
    return false;
  }
  if (keyboardMode == KEYBOARD_NUMBERS) {
    return true;
  }
  keyboardMode = keyboardMode == KEYBOARD_QWERTY_ZOOM ? KEYBOARD_T9
                                                      : KEYBOARD_QWERTY_ZOOM;
  ttsAppLog("[tts-app] keyboard mode=%u\n", static_cast<unsigned>(keyboardMode));
  return true;
}

bool TtsApp::handleMenuLongButton() {
  if (!keyboardOpen) {
    return false;
  }
  closeKeyboard();
  return true;
}

bool TtsApp::handlePowerButton() {
  if (state == State::Playing) {
    stopPlayback();
    return true;
  }
  if (synthesisBusy()) {
    return true;
  }
  if (state == State::Ready) {
    return startPlayback();
  }
  if (inputText.length() == 0) {
    openKeyboard();
    return true;
  }
  return startSynthesis();
}

bool TtsApp::hasActiveSession() const {
  return keyboardOpen || taskRunning || benchmark.running() ||
         state == State::Playing || inputText.length() > 0;
}

void TtsApp::stopAudio() {
  if (renderer.active() || state == State::Playing) {
    ttsAppLog("[tts-app] stop audio peak=%u chunks=%lu\n",
              static_cast<unsigned>(renderer.lastPeak()),
              static_cast<unsigned long>(renderer.chunksWritten()));
  }
  renderer.stop();
  playbackCursor = 0;
}

void TtsApp::stopPlayback() {
  if (taskRunning) {
    // Stopping a streamed utterance also abandons its remaining sentences.
    cancelAndStop();
    state = State::Synthesizing;
    return;
  }
  stopAudio();
  state = State::Ready;
  setStatus("Ready");
}

bool TtsApp::synthesisBusy() const {
  return taskRunning || state == State::Synthesizing || benchmark.running();
}

void TtsApp::cancelAndStop() {
  stopAudio();
  if (taskRunning) {
    cancelRequested = true;
    setStatus("Cancelling...");
    ttsAppLog("[tts-app] synth cancellation requested\n");
  }
}

void TtsApp::release() {
  if (taskRunning) {
    cancelRequested = true;
    return;
  }
  if (benchmark.running()) {
    benchmark.cancel(); // it frees its models and PCM when it ends
    return;
  }
  stopAudio();
  pcm.clear();
  tts::releaseModelCache();
}

void TtsApp::openKeyboard() {
  if (synthesisBusy()) {
    return;
  }
  keyboardOpen = true;
  keyboardMode = KEYBOARD_T9;
  textBeforeKeyboard = inputText;
  inputKeyboard.setLayout(T9KeyboardComponent::Layout::Text);
  ttsAppLog("[tts-app] keyboard open text_len=%u\n",
            static_cast<unsigned>(inputText.length()));
}

void TtsApp::openNumberKeyboard(NumericSetting setting) {
  if (synthesisBusy()) {
    return;
  }
  numericSetting = setting;
  char value[4];
  const unsigned current =
      setting == NumericSetting::GriffinLimIterations
          ? static_cast<unsigned>(griffinLimIterations)
          : static_cast<unsigned>(packedQuantTimeTile);
  snprintf(value, sizeof(value), "%u", current);
  numberText = value;
  keyboardOpen = true;
  keyboardMode = KEYBOARD_NUMBERS;
  inputKeyboard.setLayout(T9KeyboardComponent::Layout::Numbers);
  ttsAppLog("[tts-app] numeric edit setting=%s value=%u\n",
            setting == NumericSetting::GriffinLimIterations
                ? "gl_iters"
                : "packed_quant_tile",
            current);
}

void TtsApp::nextSamplePhrase() {
  if (synthesisBusy()) {
    return;
  }
  inputText = kSamplePhrases[phraseIndex];
  snprintf(status, sizeof(status), "Phrase %u/%u",
           static_cast<unsigned>(phraseIndex + 1),
           static_cast<unsigned>(kSamplePhraseCount));
  ttsAppLog("[tts-app] phrase=%u\n", static_cast<unsigned>(phraseIndex + 1));
  phraseIndex = static_cast<uint8_t>((phraseIndex + 1) % kSamplePhraseCount);
}

void TtsApp::closeKeyboard() {
  if (keyboardOpen) {
    ttsAppLog("[tts-app] keyboard close text_len=%u\n",
              static_cast<unsigned>(inputText.length()));
  }
  keyboardOpen = false;
  inputKeyboard.setLayout(T9KeyboardComponent::Layout::Text);
}

void TtsApp::applyNumberText() {
  int value = atoi(numberText.c_str());
  if (numericSetting == NumericSetting::GriffinLimIterations) {
    value = std::max(0, std::min(16, value));
    griffinLimIterations = static_cast<uint8_t>(value);
    ttsAppLog("[tts-app] gl iters set=%u\n",
              static_cast<unsigned>(griffinLimIterations));
    return;
  }
  value = std::max(1, std::min(64, value));
  packedQuantTimeTile = static_cast<uint8_t>(value);
  ttsAppLog("[tts-app] packed quant tile set=%u\n",
            static_cast<unsigned>(packedQuantTimeTile));
}

void TtsApp::toggleVocoderBackend() {
  if (synthesisBusy()) {
    return;
  }
  if (!tts::modelSupportsVocoderBackend(modelVersion)) {
    setStatus("Choose voice");
    ttsAppLog("[tts-app] backend toggle ignored model=%s; voice button active\n",
              modelVersionName());
    return;
  }
  stopAudio();
  pcm.clear();
  vocoderBackend = vocoderBackend == VocoderBackend::Neural
                       ? VocoderBackend::GriffinLim
                       : VocoderBackend::Neural;
  state = State::Idle;
  setStatus(vocoderBackend == VocoderBackend::GriffinLim ? "Backend: Griffin-Lim"
                                                          : "Backend: Neural");
  ttsAppLog("[tts-app] backend=%s gl_iters=%u\n", vocoderBackendName(),
            static_cast<unsigned>(griffinLimIterations));
}

void TtsApp::toggleModelVersion() {
  if (synthesisBusy()) {
    return;
  }
  stopAudio();
  pcm.clear();
  if (modelVersion == tts::ModelVersion::V1) {
    modelVersion = tts::ModelVersion::V2;
  } else if (modelVersion == tts::ModelVersion::V2) {
    modelVersion = tts::ModelVersion::Sano;
  } else if (modelVersion == tts::ModelVersion::Sano) {
    modelVersion = tts::ModelVersion::Atom;
  } else if (modelVersion == tts::ModelVersion::Atom) {
    modelVersion = tts::ModelVersion::Chotu;
  } else {
    modelVersion = tts::ModelVersion::V1;
  }
  if (modelVersion != tts::ModelVersion::V1) {
    vocoderBackend = VocoderBackend::Neural;
  }
  refreshVoiceCatalog();
  state = State::Idle;
  snprintf(status, sizeof(status), "Model: %s", modelVersionName());
  ttsAppLog("[tts-app] model=%s backend=%s\n", modelVersionName(),
            vocoderBackendName());
}

const char *TtsApp::vocoderBackendName() const {
  return vocoderBackend == VocoderBackend::GriffinLim ? "griffin_lim" : "neural";
}

const char *TtsApp::modelVersionName() const {
  switch (modelVersion) {
  case tts::ModelVersion::V1:
    return "V1";
  case tts::ModelVersion::V2:
    return "V2";
  case tts::ModelVersion::Sano:
    return "SANO";
  case tts::ModelVersion::Atom:
    return "ATOM";
  case tts::ModelVersion::Chotu:
    return "CHOTU";
  case tts::ModelVersion::Auto:
    return "AUTO";
  }
  return "?";
}

void TtsApp::refreshVoiceCatalog() {
  char previousVoice[tts::kVoiceIdCapacity] = {};
  strncpy(previousVoice, voiceName(), sizeof(previousVoice) - 1);

  tts::ModelPaths paths;
  tts::defaultModelPaths(paths);
  paths.version = modelVersion;
  tts::VoiceCatalog next;
  tts::listAvailableVoices(paths, next);
  if (next.count == 0) {
    strncpy(next.entries[0].id, "default", tts::kVoiceIdCapacity - 1);
    next.entries[0].id[tts::kVoiceIdCapacity - 1] = '\0';
    next.count = 1;
  }
  voiceCatalog = next;
  voiceIndex = 0;
  for (uint8_t index = 0; index < voiceCatalog.count; ++index) {
    if (strcmp(voiceCatalog.entries[index].id, previousVoice) == 0) {
      voiceIndex = index;
      break;
    }
  }
  ttsAppLog("[tts-app] voices model=%s count=%u selected=%s\n",
            modelVersionName(), static_cast<unsigned>(voiceCatalog.count),
            voiceName());
}

void TtsApp::cycleVoice() {
  if (synthesisBusy()) {
    return;
  }
  if (voiceCatalog.count <= 1) {
    snprintf(status, sizeof(status), "Voice: %s", voiceName());
    ttsAppLog("[tts-app] voice selection unchanged model=%s voice=%s\n",
              modelVersionName(), voiceName());
    return;
  }
  stopAudio();
  pcm.clear();
  voiceIndex = static_cast<uint8_t>((voiceIndex + 1) % voiceCatalog.count);
  state = State::Idle;
  snprintf(status, sizeof(status), "Voice: %s", voiceName());
  ttsAppLog("[tts-app] voice=%s model=%s\n", voiceName(),
            modelVersionName());
}

const char *TtsApp::voiceName() const {
  if (voiceCatalog.count == 0 || voiceIndex >= voiceCatalog.count ||
      voiceCatalog.entries[voiceIndex].id[0] == '\0') {
    return "default";
  }
  return voiceCatalog.entries[voiceIndex].id;
}

const char *TtsApp::voiceButtonLabel() const {
  const char *name = voiceName();
  if (strlen(name) <= 8) return name;
  // Accent-prefixed names (Chotu's "am_michael") fit without the prefix.
  const char *base = strrchr(name, '_');
  return base && base[1] && strlen(base + 1) <= 8 ? base + 1 : "VOICE";
}

void TtsApp::drawKeyboard(Adafruit_GFX &gfx) {
  if (keyboardMode == KEYBOARD_NUMBERS) {
    inputKeyboard.draw(gfx, numberText, 2);
    return;
  }
  if (keyboardMode == KEYBOARD_QWERTY_ZOOM) {
    zoomKeyboard.draw(gfx, inputText, MAX_TEXT_LENGTH);
    return;
  }
  inputKeyboard.draw(gfx, inputText, MAX_TEXT_LENGTH);
}

void TtsApp::drawMain(Adafruit_GFX &gfx) {
  gfx.setTextColor(1);
  drawCentered(gfx, "TTS", 8, 2);
  if (tts::kBenchmarkEnabled) {
    uiDrawButton(gfx, kTestButton, benchmark.running() ? "STOP" : "TEST",
                 benchmark.running() || press.isPressed(kTestButtonId));
  }
  gfx.setTextSize(1);
  gfx.setCursor(10, 28);
  gfx.print(status);
  drawWrappedPreview(gfx, inputText);

  char meta[48];
  if (pcm.frameCount() > 0) {
    snprintf(meta, sizeof(meta), "%lu samples @ %luHz",
             static_cast<unsigned long>(pcm.frameCount()),
             static_cast<unsigned long>(pcm.sampleRateHz()));
  } else {
    snprintf(meta, sizeof(meta), "Models: /sdcard/tts");
  }
  gfx.setCursor(10, 110);
  gfx.print(meta);

  char parameterLabel[9];
  if (vocoderBackend == VocoderBackend::GriffinLim) {
    snprintf(parameterLabel, sizeof(parameterLabel), "ITR %u",
             static_cast<unsigned>(griffinLimIterations));
  } else {
    snprintf(parameterLabel, sizeof(parameterLabel), "TILE %u",
             static_cast<unsigned>(packedQuantTimeTile));
  }
  const bool backendSupported =
      tts::modelSupportsVocoderBackend(modelVersion);
  uiDrawButton(
      gfx, kBackendButton,
      backendSupported
          ? (vocoderBackend == VocoderBackend::GriffinLim ? "GL" : "NEURAL")
          : voiceButtonLabel(),
      (backendSupported &&
       vocoderBackend == VocoderBackend::GriffinLim) ||
          press.isPressed(kBackendButtonId));
  uiDrawButton(gfx, kParameterButton, parameterLabel,
               press.isPressed(kParameterButtonId));
  uiDrawButton(gfx, kModelButton, modelVersionName(),
               modelVersion != tts::ModelVersion::V1 ||
                    press.isPressed(kModelButtonId));

  uiDrawButton(gfx, kInputButton, "INPUT", press.isPressed(kInputButtonId));
  uiDrawButton(gfx, kSpeakButton, "SPEAK",
               state == State::Synthesizing || press.isPressed(kSpeakButtonId));
  if (state == State::Playing) {
    uiDrawButton(gfx, kPlaybackButton, "STOP", true);
  } else if (pcm.frameCount() > 0) {
    uiDrawButton(gfx, kPlaybackButton, "PLAY",
                 press.isPressed(kPlaybackButtonId));
  }
}

bool TtsApp::handleKeyboardTouch(const TouchPoint &point) {
  if (keyboardMode == KEYBOARD_NUMBERS) {
    KeyboardEvent event = inputKeyboard.hitTest(point, numberText, 2);
    if (event.action == KEY_NONE) {
      return false;
    }
    if (event.action == KEY_OK) {
      applyNumberText();
      closeKeyboard();
      setStatus("Ready to speak");
    }
    return true;
  }

  KeyboardEvent event =
      keyboardMode == KEYBOARD_QWERTY_ZOOM
          ? zoomKeyboard.hitTest(point, inputText.length(), MAX_TEXT_LENGTH)
          : inputKeyboard.hitTest(point, inputText, MAX_TEXT_LENGTH);
  if (event.action == KEY_NONE) {
    return false;
  }
  if (keyboardMode == KEYBOARD_QWERTY_ZOOM) {
    if (event.action == KEY_CHAR && inputText.length() < MAX_TEXT_LENGTH) {
      inputText += event.value;
    } else if (event.action == KEY_SPACE &&
               inputText.length() < MAX_TEXT_LENGTH) {
      inputText += ' ';
    } else if (event.action == KEY_BACKSPACE && inputText.length() > 0) {
      inputText.remove(inputText.length() - 1);
    }
  }
  if (event.action == KEY_OK) {
    // A running synthesis still owns pcm; its result is for the old text.
    if (inputText != textBeforeKeyboard && !taskRunning) {
      stopAudio();
      pcm.clear();
      if (state != State::Synthesizing) {
        state = State::Idle;
      }
    }
    closeKeyboard();
    setStatus("Ready to speak");
  }
  return true;
}

void TtsApp::startBenchmark() {
  if (synthesisBusy()) {
    return;
  }
  if (!sdStorageMounted()) {
    state = State::Error;
    setStatus("SD card not mounted");
    return;
  }
  // Its baselines should not count this screen's audio.
  stopAudio();
  pcm.clear();
  state = State::Idle;
  if (!benchmark.start(synthesisOptions())) {
    setStatus("Test could not start");
    ttsAppLog("[tts-app] benchmark start failed\n");
    return;
  }
  benchmarkShown = true;
  ttsAppLog("[tts-app] benchmark started; report prints when done\n");
}

bool TtsApp::startSynthesis() {
  if (synthesisBusy()) {
    ttsAppLog("[tts-app] synth ignored already running\n");
    return true;
  }
  if (!sdStorageMounted()) {
    state = State::Error;
    setStatus("SD card not mounted");
    ttsAppLog("[tts-app] synth blocked sd not mounted\n");
    return true;
  }
  if (inputText.length() == 0) {
    state = State::Error;
    setStatus("No text");
    ttsAppLog("[tts-app] synth blocked empty text\n");
    return true;
  }

  tts::ModelPaths paths;
  tts::defaultModelPaths(paths);
  paths.version = modelVersion;
  paths.voice = voiceName();
  char missing[96] = {};
  if (!tts::modelFilesPresent(paths, missing, sizeof(missing))) {
    state = State::Error;
    snprintf(status, sizeof(status), "Missing %.80s", missing);
    ttsAppLog("[tts-app] synth blocked model=%s missing=%s\n",
              modelVersionName(), missing);
    return true;
  }

  stopAudio();
  strncpy(taskText, inputText.c_str(), sizeof(taskText) - 1);
  taskText[sizeof(taskText) - 1] = '\0';
  lastResult = tts::SynthesisResult();
  taskDone = false;
  cancelRequested = false;
  taskRunning = true;
  state = State::Synthesizing;
  setStatus("Synthesizing...");
  ttsAppLog("[tts-app] synth task create text_len=%u\n",
            static_cast<unsigned>(strlen(taskText)));
  playbackRetryAt = millis();
  if (tts::modelStreamsPcm(modelVersion)) {
    leadFrames = playbackLead.frames(modelVersion, strlen(taskText), 24000);
    ttsAppLog("[tts-app] playback lead_ms=%u rtf=%.3f ms_per_char=%.1f\n",
              static_cast<unsigned>(leadFrames * 1000ULL / 24000),
              playbackLead.rtf(), playbackLead.secondsPerChar() * 1000.0f);
  }

  TaskHandle_t created = nullptr;
  if (xTaskCreatePinnedToCore(synthesisTaskEntry, "tts-synth", kTaskStackBytes,
                              this, kTaskPriority, &created,
                              kTaskCore) != pdPASS) {
    taskRunning = false;
    state = State::Error;
    setStatus("Task create failed");
    ttsAppLog("[tts-app] synth task create failed\n");
    return true;
  }
  ttsAppLog("[tts-app] synth worker created stack_bytes=%u core=%d\n",
            static_cast<unsigned>(kTaskStackBytes),
            static_cast<int>(kTaskCore));
  return true;
}

bool TtsApp::startPlayback() {
  if (pcm.frameCount() == 0 ||
      (taskRunning && !tts::modelStreamsPcm(modelVersion))) {
    return false;
  }
  stopAudio();
  playbackCursor = 0;
  firstBurst = 0;
  leadReached = false;

  AudioPlaybackStream stream;
  stream.user = this;
  stream.fillPcm16 = fillPlayback;

  AudioPlaybackConfig config;
  config.sampleRate = pcm.sampleRateHz();
  config.chunkFrames = 256;
  config.volumePercent = 100;

  char error[32];
  ttsAppLog("[tts-app] playback begin frames=%u rate=%u\n",
            static_cast<unsigned>(pcm.frameCount()),
            static_cast<unsigned>(pcm.sampleRateHz()));
  if (!renderer.begin(stream, config, error, sizeof(error))) {
    ttsAppLog("[tts-app] playback begin failed error=\"%s\"\n", error);
    if (taskRunning) {
      // Mid-synthesis the kernels' internal scratch can leave no room for
      // the playback task: retry shortly (or play once synthesis ends).
      playbackRetryAt = millis() + kPlaybackRetryMs;
      return true;
    }
    state = State::Error;
    setStatus(error);
    return true;
  }
  state = State::Playing;
  setStatus("Playing");
  return true;
}

void TtsApp::finishSynthesis() {
  if (tts::modelStreamsPcm(modelVersion)) {
    playbackLead.learn(modelVersion, strlen(taskText), lastResult);
  }
  if (lastResult.ok) {
    ttsAppLog("[tts-app] synth ok frames=%u rate=%u elapsed_ms=%u\n",
              static_cast<unsigned>(lastResult.frames),
              static_cast<unsigned>(lastResult.sampleRateHz),
              static_cast<unsigned>(lastResult.elapsedMs));
    if (state == State::Playing) {
      return; // Streaming playback continues through the last sentence.
    }
    state = State::Ready;
    setStatus("Ready");
    if (kAutoPlaybackAfterSynthesis) {
      startPlayback();
    }
    return;
  }
  stopAudio();
  if (strcmp(lastResult.error, "Cancelled") == 0) {
    state = State::Idle;
    setStatus("Cancelled");
    ttsAppLog("[tts-app] synth cancelled\n");
    return;
  }
  state = State::Error;
  setStatus(lastResult.error[0] != '\0' ? lastResult.error : "Synthesis failed");
  ttsAppLog("[tts-app] synth failed error=\"%s\"\n", status);
}

void TtsApp::setStatus(const char *nextStatus) {
  strncpy(status, nextStatus != nullptr ? nextStatus : "", sizeof(status) - 1);
  status[sizeof(status) - 1] = '\0';
}

void TtsApp::synthesisTaskEntry(void *user) {
  TtsApp *app = static_cast<TtsApp *>(user);
  if (app != nullptr) {
    app->synthesisTask();
  }
  vTaskDelete(nullptr);
}

bool TtsApp::synthesisCancelled(void *user) {
  TtsApp *app = static_cast<TtsApp *>(user);
  return app != nullptr && app->cancelRequested.load();
}

tts::SynthesisOptions TtsApp::synthesisOptions() const {
  tts::SynthesisOptions options;
  options.vocoderBackend = vocoderBackendName();
  options.griffinLimIterations = griffinLimIterations;
  options.packedQuantTimeTile = packedQuantTimeTile;
  return options;
}

void TtsApp::synthesisTask() {
  LockscreenGuard sleepGuard;
  ttsAppLog("[tts-app] synth task stack_hwm_start=%u\n",
            currentTaskStackHighWaterMark());
  tts::ModelPaths paths;
  tts::defaultModelPaths(paths);
  paths.version = modelVersion;
  paths.voice = voiceName();
  tts::SynthesisOptions options = synthesisOptions();
  options.shouldCancel = synthesisCancelled;
  options.cancelUser = this;
  lastResult = tts::synthesizeToPcm(taskText, paths, options, pcm);
  ttsAppLog("[tts-app] synth task stack_hwm_end=%u\n",
            currentTaskStackHighWaterMark());
  taskRunning = false;
  taskDone = true;
}

size_t TtsApp::fillPlayback(void *user, int16_t *stereoFrames,
                            size_t frameCount) {
  TtsApp *app = static_cast<TtsApp *>(user);
  if (app == nullptr || stereoFrames == nullptr) {
    return 0;
  }
  // Read before copying: once synthesis has finished, all of its PCM is
  // already appended, so an empty copy really is the end.
  const bool producing = app->taskRunning.load();
  if (!app->leadReached && producing) {
    const size_t buffered = app->pcm.frameCount();
    if (app->firstBurst == 0) {
      app->firstBurst = buffered;
    }
    if (buffered == 0 || buffered < app->firstBurst + app->leadFrames) {
      memset(stereoFrames, 0, frameCount * 2 * sizeof(int16_t));
      return frameCount;
    }
  }
  app->leadReached = true;
  const size_t frames =
      app->pcm.copyMono(app->playbackCursor, stereoFrames, frameCount);
  if (frames == 0) {
    if (!producing) {
      return 0;
    }
    // Streaming caught up with synthesis: play silence until the next
    // sentence arrives.
    memset(stereoFrames, 0, frameCount * 2 * sizeof(int16_t));
    return frameCount;
  }
  // Widen the mono copy to stereo in place, back to front.
  for (size_t i = frames; i-- > 0;) {
    stereoFrames[i * 2 + 1] = stereoFrames[i];
    stereoFrames[i * 2] = stereoFrames[i];
  }
  app->playbackCursor += frames;
  return frames;
}
