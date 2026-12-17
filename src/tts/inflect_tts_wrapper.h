#ifndef INFLECT_TTS_WRAPPER_H
#define INFLECT_TTS_WRAPPER_H

#include <atomic>
#include <mutex>
#include <stddef.h>
#include <stdint.h>

namespace tts {

constexpr size_t kVoiceIdCapacity = 32;
constexpr size_t kMaxVoiceCount = 8;

enum class ModelVersion : uint8_t {
  Auto,
  V1,
  V2,
  Sano,
  Atom,
  Chotu,
};

struct VoiceInfo {
  char id[kVoiceIdCapacity] = {};
};

struct VoiceCatalog {
  VoiceInfo entries[kMaxVoiceCount] = {};
  uint8_t count = 0;
};

struct ModelPaths {
  const char *acoustic = nullptr;
  const char *vocoder = nullptr;
  const char *cmudict = nullptr;
  const char *v2Model = nullptr;
  const char *v2Lexicon = nullptr;
  const char *sanoModel = nullptr;
  const char *sanoLexicon = nullptr;
  const char *sanoDirectory = nullptr;
  const char *atomModel = nullptr;
  const char *atomLexicon = nullptr;
  const char *chotuModel = nullptr;
  const char *chotuLexicon = nullptr;
  const char *voice = "default";
  ModelVersion version = ModelVersion::Auto;
};

struct SynthesisOptions {
  int speakerId = 0;
  int vocoderChunkFrames = 96;
  const char *vocoderBackend = nullptr;
  int griffinLimIterations = 8;
  int packedQuantTimeTile = 8;
  float lengthScale = 1.0f;
  float pitchScale = 1.0f;
  float energyScale = 1.0f;
  float v2Speed = 1.0f;
  float v2Variation = 0.667f;
  float sanoSpeakingRate = 1.0f;
  uint64_t seed = 1234;
  uint64_t v2Seed = 7;
  uint32_t atomSeed = 7717;
  int v2DecoderChunkFrames = 32;
  bool (*shouldCancel)(void *user) = nullptr;
  void *cancelUser = nullptr;
};

class PcmBuffer {
public:
  PcmBuffer() = default;
  ~PcmBuffer();

  PcmBuffer(const PcmBuffer &) = delete;
  PcmBuffer &operator=(const PcmBuffer &) = delete;

  bool reserve(size_t frames);
  bool appendMono(const int16_t *samples, size_t count);
  // Copies up to count frames starting at offset and returns how many were
  // copied. Safe from another task while synthesis appends (streaming).
  size_t copyMono(size_t offset, int16_t *dst, size_t count) const;
  void clear();

  size_t frameCount() const { return frames.load(); }
  uint32_t sampleRateHz() const { return sampleRate; }
  void setSampleRateHz(uint32_t nextSampleRate) { sampleRate = nextSampleRate; }

private:
  // Guards the pcm pointer swap in reserve() against concurrent copies.
  mutable std::mutex lock;
  int16_t *pcm = nullptr;
  std::atomic<size_t> frames{0};
  size_t capacity = 0;
  uint32_t sampleRate = 24000;
};

struct SynthesisResult {
  bool ok = false;
  char error[96] = {};
  uint32_t elapsedMs = 0;
  uint32_t setupMs = 0; // of elapsedMs, before synthesis began (model load)
  size_t frames = 0;
  uint32_t sampleRateHz = 24000;
  ModelVersion modelVersion = ModelVersion::Auto;
};

bool defaultModelPaths(ModelPaths &paths);
// Frees models kept loaded between utterances (Atom, Chotu).
void releaseModelCache();
bool listAvailableVoices(const ModelPaths &paths, VoiceCatalog &catalog);
bool modelSupportsVocoderBackend(ModelVersion version);
// True when the model appends whole sentences faster than realtime, so its
// PCM can play while later sentences are still being synthesized.
bool modelStreamsPcm(ModelVersion version);
bool modelFilesPresent(const ModelPaths &paths, char *missing, size_t missingSize);
SynthesisResult synthesizeToPcm(const char *text, const ModelPaths &paths,
                                const SynthesisOptions &options,
                                PcmBuffer &out);

} // namespace tts

#endif
