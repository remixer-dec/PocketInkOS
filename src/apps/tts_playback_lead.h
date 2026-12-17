#ifndef TTS_PLAYBACK_LEAD_H
#define TTS_PLAYBACK_LEAD_H

#include "tts/inflect_tts_wrapper.h"

#include <stddef.h>

// Streaming synthesis appends audio in bursts, one per model step. If it runs
// slower than realtime, playback that starts at the first burst runs dry
// mid-speech. Holding back an extra D * (1 - 1/RTF) of audio, D being the
// expected duration, lets it play through. Audio per character and the RTF
// are learned per model from totals over earlier utterances, seeded with a
// prior, so a short text (mostly fixed leading and trailing silence) barely
// moves them. Voices differ in pace, but at an RTF near 1 that changes the
// lead by only a fraction of a second.
class TtsPlaybackLead {
public:
  // Frames to buffer beyond the first burst before playing `chars` of text.
  size_t frames(tts::ModelVersion model, size_t chars, uint32_t sampleRate) {
    select(model);
    const float rtf = this->rtf() + kRtfMargin;
    if (rtf <= 1.0f) return 0;
    return static_cast<size_t>(chars * secondsPerChar() * (1.0f - 1.0f / rtf) * sampleRate);
  }

  void learn(tts::ModelVersion model, size_t chars, const tts::SynthesisResult &result) {
    if (!result.ok || chars == 0 || result.frames == 0) return;
    select(model);
    const float seconds = static_cast<float>(result.frames) / result.sampleRateHz;
    chars_ += chars;
    seconds_ += seconds;
    busySeconds_ += (result.elapsedMs - result.setupMs) / 1000.0f;
    // Halving the totals keeps recent utterances weighing the most.
    if (chars_ > kMemoryChars) {
      chars_ *= 0.5f;
      seconds_ *= 0.5f;
      busySeconds_ *= 0.5f;
    }
  }

  float rtf() const { return busySeconds_ / seconds_; }
  float secondsPerChar() const { return seconds_ / chars_; }

private:
  // A long af_nicole text ran at 1.077 against a learned 1.024, with 15%
  // more audio than estimated; 0.05 left a short gap, 0.10 covers it.
  static constexpr float kRtfMargin = 0.10f;
  static constexpr float kPriorChars = 100.0f, kMemoryChars = 1000.0f;

  tts::ModelVersion model_ = tts::ModelVersion::Auto;
  // Prior: Chotu af_nicole, the slowest speaker, at RTF 1.1.
  float chars_ = kPriorChars;
  float seconds_ = kPriorChars * 0.085f;
  float busySeconds_ = seconds_ * 1.1f;

  void select(tts::ModelVersion model) {
    if (model == model_) return;
    *this = TtsPlaybackLead();
    model_ = model;
  }
};

#endif
