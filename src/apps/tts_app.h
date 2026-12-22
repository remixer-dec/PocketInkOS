#ifndef TTS_APP_H
#define TTS_APP_H

#include "apps/tts_playback_lead.h"
#include "sys/audio/audio_playback_renderer.h"
#include "sys/services/touch_input.h"
#include "tts/inflect_tts_wrapper.h"
#include "tts/tts_benchmark.h"
#include "ui/components/t9_keyboard_component.h"
#include "ui/ui_helpers.h"
#include "ui/qwerty_zoom/qwerty_zoom_keyboard_component.h"

#include <Adafruit_GFX.h>
#include <atomic>
#include <stddef.h>
#include <stdint.h>

class TtsApp {
public:
  enum class State : uint8_t { Idle, Synthesizing, Ready, Playing, Error };

  void reset();
  void draw(Adafruit_GFX &gfx);
  bool update();
  bool handleTouch(const TouchPoint &point);
  bool handleMenuButton();
  bool handleMenuDoubleButton();
  bool handleMenuLongButton();
  bool handlePowerButton();
  bool hasActiveSession() const;
  void stopAudio();
  void cancelAndStop();
  void release();

private:
  enum KeyboardMode : uint8_t {
    KEYBOARD_T9,
    KEYBOARD_QWERTY_ZOOM,
    KEYBOARD_NUMBERS
  };
  enum class VocoderBackend : uint8_t { Neural, GriffinLim };
  enum class NumericSetting : uint8_t {
    GriffinLimIterations,
    PackedQuantTimeTile,
  };

  static const int MAX_TEXT_LENGTH = 120;

  String inputText = "hey";
  String textBeforeKeyboard;
  String numberText;
  State state = State::Idle;
  bool keyboardOpen = false;
  KeyboardMode keyboardMode = KEYBOARD_T9;
  VocoderBackend vocoderBackend = VocoderBackend::Neural;
  tts::ModelVersion modelVersion = tts::ModelVersion::V2;
  uint8_t griffinLimIterations = 4;
  uint8_t packedQuantTimeTile = 32;
  NumericSetting numericSetting = NumericSetting::GriffinLimIterations;
  tts::VoiceCatalog voiceCatalog;
  uint8_t voiceIndex = 0;
  uint8_t phraseIndex = 0;
  char status[96] = "Enter text";
  char taskText[MAX_TEXT_LENGTH + 1] = {};
  std::atomic<bool> taskRunning{false};
  std::atomic<bool> taskDone{false};
  std::atomic<bool> cancelRequested{false};

  tts::PcmBuffer pcm;
  tts::SynthesisResult lastResult;
  AudioPlaybackRenderer renderer;
  size_t playbackCursor = 0;
  // Streaming playback plays silence until leadFrames beyond the first burst
  // are buffered (or synthesis ends); fillPlayback owns the last two.
  TtsPlaybackLead playbackLead;
  size_t leadFrames = 0;
  size_t firstBurst = 0;
  bool leadReached = false;
  uint32_t playbackRetryAt = 0; // millis(); a failed streaming start retries
  UiPressFeedback press;
  tts::Benchmark benchmark;
  bool benchmarkShown = false; // status shows the benchmark's line

  T9KeyboardComponent inputKeyboard;
  QwertyZoomKeyboardComponent zoomKeyboard;

  void openKeyboard();
  void openNumberKeyboard(NumericSetting setting);
  void closeKeyboard();
  void nextSamplePhrase();
  void applyNumberText();
  void toggleVocoderBackend();
  void toggleModelVersion();
  void refreshVoiceCatalog();
  void cycleVoice();
  const char *vocoderBackendName() const;
  const char *modelVersionName() const;
  const char *voiceName() const;
  const char *voiceButtonLabel() const;
  void drawKeyboard(Adafruit_GFX &gfx);
  void drawMain(Adafruit_GFX &gfx);
  bool handleKeyboardTouch(const TouchPoint &point);
  bool startSynthesis();
  void startBenchmark();
  bool startPlayback();
  void stopPlayback();
  bool synthesisBusy() const;
  tts::SynthesisOptions synthesisOptions() const;
  void finishSynthesis();
  void setStatus(const char *nextStatus);
  static void synthesisTaskEntry(void *user);
  static bool synthesisCancelled(void *user);
  void synthesisTask();
  static size_t fillPlayback(void *user, int16_t *stereoFrames,
                             size_t frameCount);
};

#endif
