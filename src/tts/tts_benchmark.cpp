#include "tts/tts_benchmark.h"

#if ENABLE_TTS_BENCHMARK

#include "atom_model.h"
#include "inflect-nano.h"
#include "psram_vector.h"
#include "sys/psram_allocator.h"
#include "sys/services/lockscreen_guard.h"

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#if __has_include(<esp_rom_sys.h>)
#include <esp_rom_sys.h>
#define TTS_BENCH_HAS_ROM_PRINTF 1
#else
#define TTS_BENCH_HAS_ROM_PRINTF 0
#endif

namespace tts {
namespace {

const char *const kPhrases[] = {
    "hey",
    "The quick brown fox jumps over the lazy dog.",
    "First, close the window; second, turn off the lamp; finally, lock the door.",
};
constexpr size_t kPhraseCount = sizeof(kPhrases) / sizeof(kPhrases[0]);
// Inflect V1 and V2 are left out: minutes per sentence.
constexpr ModelVersion kModels[] = {ModelVersion::Sano, ModelVersion::Atom, ModelVersion::Chotu};

// One Sano voice per architecture, none above this size.
constexpr uint32_t kMaxSanoParameters = 1000000;

// Hot runs of the same phrases and voices on the device, 2026-12-17.
struct Reference {
  ModelVersion model;
  const char *voice;
  size_t phrase;
  uint32_t samples, totalMs;
};
constexpr Reference kReferences[] = {
    {ModelVersion::Atom, "sophia", 0, 18900, 502},
    {ModelVersion::Atom, "sophia", 2, 155100, 4630},
    {ModelVersion::Chotu, "af_bella", 0, 32400, 1221},
    {ModelVersion::Chotu, "af_bella", 2, 160200, 6456},
};

constexpr size_t kTextBytes = 16 * 1024; // of rows and of checks
constexpr uint32_t kTaskStackBytes = 16384;
constexpr int kInternal = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
constexpr int kPsram = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;

enum class Path { Cold, Hot, Uncached };
constexpr Path kPaths[] = {Path::Cold, Path::Hot, Path::Uncached};
constexpr const char *kPathNames[] = {"cold", "hot", "uncached"};

// Only Atom and Chotu stay loaded between runs; for the others a hot run
// would repeat the cold one. Sano repeats the shortest phrase without its
// cache of unpacked weights.
bool hasRun(Path path, ModelVersion model, size_t phrase) {
  if (path == Path::Hot) return model == ModelVersion::Atom || model == ModelVersion::Chotu;
  return path == Path::Cold || (model == ModelVersion::Sano && phrase == 0);
}

const char *modelName(ModelVersion version) {
  switch (version) {
  case ModelVersion::V1: return "V1";
  case ModelVersion::V2: return "V2";
  case ModelVersion::Sano: return "SANO";
  case ModelVersion::Atom: return "ATOM";
  case ModelVersion::Chotu: return "CHOTU";
  case ModelVersion::Auto: break;
  }
  return "AUTO";
}

bool benchmarked(ModelVersion model, const VoiceCatalog &catalog, uint8_t index) {
  const VoiceInfo &voice = catalog.entries[index];
  if (model != ModelVersion::Sano) { // the voices share one model
    for (const Reference &reference : kReferences) {
      if (reference.model == model && strcmp(reference.voice, voice.id) == 0) return true;
    }
    return false;
  }
  if (voice.parameters > kMaxSanoParameters) return false;
  for (uint8_t i = 0; i < index; ++i) {
    if (catalog.entries[i].parameters <= kMaxSanoParameters &&
        strcmp(catalog.entries[i].graph, voice.graph) == 0) return false;
  }
  return true;
}

// Refused internal RAM requests. The matrix kernels then take smaller tiles
// or PSRAM, which is slower but reports nothing.
std::atomic<uint32_t> refusals{0}, smallestRefusal{0};

void onAllocationFailed(size_t bytes, uint32_t caps, const char *) {
  if ((caps & MALLOC_CAP_INTERNAL) == 0) return;
  ++refusals;
  if (smallestRefusal == 0 || bytes < smallestRefusal) smallestRefusal = bytes;
}

// Expands Q4_0 rows, as Atom and Chotu do for every weight they use.
// Returns cycles per value; wrong counts values that differ from ggml's.
double timeQ4Rows(uint32_t &wrong) {
  constexpr int kRows = 512, kValues = 192, kBlockBytes = 18;
  constexpr size_t kRowBytes = kValues / 32 * kBlockBytes;
  inflect::PsramVector<uint8_t> weights(kRows * kRowBytes);
  uint32_t seed = 1;
  for (uint8_t &byte : weights) byte = (seed = seed * 1664525u + 1013904223u) >> 24;
  for (size_t at = 0; at < weights.size(); at += kBlockBytes) {
    weights[at] = 0x00; // scale 1.0 as a half
    weights[at + 1] = 0x3C;
  }
  const inflect::AtomMatrix matrix{weights.data(), GGML_TYPE_Q4_0, kValues, kRows, kRowBytes};
  std::vector<float> row(kValues);
  uint32_t cycles = 0;
  wrong = 0;
  for (int r = 0; r < kRows; ++r) {
    const uint32_t startedAt = inflect::runtime_now_cycles();
    inflect::atom_matrix_row(matrix, r, row.data(), nullptr);
    cycles += inflect::runtime_now_cycles() - startedAt;
    for (int i = 0; i < kValues; ++i) {
      const uint8_t pair = weights[r * kRowBytes + i / 32 * kBlockBytes + 2 + i % 16];
      wrong += row[i] != static_cast<float>((i % 32 < 16 ? pair & 15 : pair >> 4) - 8);
    }
  }
  return static_cast<double>(cycles) / (kRows * kValues);
}

// Prints in pieces, so no single console call is long.
void consolePrint(const char *text) {
  char piece[256];
  for (size_t left = strlen(text); left > 0;) {
    const size_t size = std::min(left, sizeof(piece) - 1);
    memcpy(piece, text, size);
    piece[size] = '\0';
#if TTS_BENCH_HAS_ROM_PRINTF
    esp_rom_printf("%s", piece);
#else
    Serial.print(piece);
#endif
    text += size;
    left -= size;
    vTaskDelay(1);
  }
}

int kb(size_t baseline, size_t value) {
  return static_cast<int>((static_cast<long long>(baseline) - static_cast<long long>(value)) / 1024);
}

// The number after name in text; 0 without it.
uint32_t numberAfter(const char *text, const char *name) {
  const char *at = strstr(text, name);
  return at != nullptr ? strtoul(at + strlen(name), nullptr, 10) : 0;
}

} // namespace

void Benchmark::Text::appendf(const char *format, ...) {
  va_list args;
  va_start(args, format);
  const int written = vsnprintf(data + length, kTextBytes - length, format, args);
  va_end(args);
  length = std::min(length + std::max(written, 0), kTextBytes - 1);
}

bool Benchmark::start(const SynthesisOptions &settings) {
  if (active) return false;
  options = settings;
  options.shouldCancel = shouldCancel;
  options.cancelUser = this;
  char *memory = static_cast<char *>(psram::allocate(2 * kTextBytes));
  if (memory == nullptr) return false;
  rows = Text{memory};
  checks = Text{memory + kTextBytes};
  rows.appendf("%s", ""); // ends each with a NUL
  checks.appendf("%s", "");
  cancelled = false;
  active = true;
  setLine("Test starting...");
  if (xTaskCreatePinnedToCore(taskEntry, "tts-bench", kTaskStackBytes, this, 1, nullptr, 1) !=
      pdPASS) {
    psram::release(memory);
    active = false;
    setLine("Test task create failed");
    return false;
  }
  return true;
}

void Benchmark::status(char *out, size_t size) const {
  std::lock_guard<std::mutex> guard(lock);
  snprintf(out, size, "%s", line);
}

void Benchmark::setLine(const char *format, ...) {
  std::lock_guard<std::mutex> guard(lock);
  va_list args;
  va_start(args, format);
  vsnprintf(line, sizeof(line), format, args);
  va_end(args);
}

void Benchmark::taskEntry(void *user) {
  static_cast<Benchmark *>(user)->run();
  vTaskDelete(nullptr);
}

// Takes two timings and kernel warnings from the synthesis log and drops the rest of it.
void Benchmark::readLog(const char *text, void *user) {
  Benchmark *self = static_cast<Benchmark *>(user);
  self->lexiconMs += numberAfter(text, "lexicon_ms=");
  self->frontendMs += numberAfter(text, "frontend_ms=");
  if (strstr(text, "[SanoConv]") != nullptr) self->checks.appendf("%s", text);
}

bool Benchmark::shouldCancel(void *user) {
  return static_cast<Benchmark *>(user)->cancelled.load();
}

void Benchmark::run() {
  LockscreenGuard sleepGuard;
  setLogSink(readLog, this);
  heap_caps_register_failed_alloc_callback(onAllocationFailed);

  struct Voice { ModelVersion model; char id[kVoiceIdCapacity]; };
  inflect::PsramVector<Voice> voices;
  size_t total = 0;
  uint32_t walkMs = 0;
  for (ModelVersion model : kModels) {
    ModelPaths paths;
    defaultModelPaths(paths);
    paths.version = model;
    char missing[96];
    if (!modelFilesPresent(paths, missing, sizeof(missing))) {
      checks.appendf("skipped %s: missing %s\n", modelName(model), missing);
      continue;
    }
    VoiceCatalog catalog;
    const uint32_t startedAt = millis();
    listAvailableVoices(paths, catalog);
    walkMs = std::max<uint32_t>(walkMs, millis() - startedAt);
    for (uint8_t i = 0; i < catalog.count; ++i) {
      if (!benchmarked(model, catalog, i)) continue;
      const VoiceInfo &entry = catalog.entries[i];
      if (model == ModelVersion::Sano) {
        checks.appendf("sano voice %s: %s, %u parameters\n", entry.id, entry.graph,
                       static_cast<unsigned>(entry.parameters));
      }
      Voice voice{model, ""};
      snprintf(voice.id, sizeof(voice.id), "%s", entry.id);
      voices.push_back(voice);
      for (size_t p = 0; p < kPhraseCount; ++p) {
        for (Path path : kPaths) total += hasRun(path, model, p);
      }
    }
  }
  checks.appendf("walk of the SD card: %u ms, only when voices are listed\n",
                 static_cast<unsigned>(walkMs));
  checks.appendf("cpu %u MHz\n", static_cast<unsigned>(getCpuFrequencyMhz()));
  releaseModelCache();
  checks.appendf("internal RAM with no model loaded: free %u, largest block %u\n",
                 static_cast<unsigned>(heap_caps_get_free_size(kInternal)),
                 static_cast<unsigned>(heap_caps_get_largest_free_block(kInternal)));

  rows.appendf("model,voice,phrase,path,ok,first_audio_ms,ttfs_ms,total_ms,setup_ms,audio_ms,"
               "rtf,synth_rtf,peak_internal_kb,peak_psram_kb,held_internal_kb,held_psram_kb,"
               "lexicon_load_ms,frontend_ms,refusals,smallest_refusal,error\n");
  char started[64];
  snprintf(started, sizeof(started), "\n[bench] %u runs, then one report\n", static_cast<unsigned>(total));
  consolePrint(started);
  size_t index = 0;
  for (size_t v = 0; v < voices.size() && !cancelled; ++v) {
    const Voice &voice = voices[v];
    ModelPaths paths;
    defaultModelPaths(paths);
    paths.version = voice.model;
    paths.voice = voice.id;
    for (size_t p = 0; p < kPhraseCount && !cancelled; ++p) {
      size_t baseInternal = 0, basePsram = 0;
      uint32_t coldSynthMs = 0;
      for (const Path path : kPaths) {
        if (cancelled) break;
        if (!hasRun(path, voice.model, p)) continue;
        ++index;
        const char *pathName = kPathNames[static_cast<size_t>(path)];
        options.sanoWeightCache = path != Path::Uncached;
        setLine("Test %u/%u %s %.16s #%u %s", static_cast<unsigned>(index),
                static_cast<unsigned>(total), modelName(voice.model), voice.id,
                static_cast<unsigned>(p + 1), pathName);
        pcm.clear();
        if (path != Path::Hot) {
          releaseModelCache();
          // Hot runs keep this baseline, so their peak includes the cached model.
          baseInternal = heap_caps_get_free_size(kInternal);
          basePsram = heap_caps_get_free_size(kPsram);
        }
        lexiconMs = frontendMs = 0;
        refusals = smallestRefusal = 0;
        const size_t freeInternal = heap_caps_get_free_size(kInternal);
        const size_t largestInternal = heap_caps_get_largest_free_block(kInternal);
        heap_caps_monitor_local_minimum_free_size_start();
        const uint32_t startedAt = millis();
        const SynthesisResult result = synthesizeToPcm(kPhrases[p], paths, options, pcm);
        const uint32_t totalMs = millis() - startedAt;
        const size_t minInternal = heap_caps_get_minimum_free_size(kInternal);
        const size_t minPsram = heap_caps_get_minimum_free_size(kPsram);
        heap_caps_monitor_local_minimum_free_size_stop();

        const uint32_t firstAudioMs = pcm.firstFrameMs() ? pcm.firstFrameMs() - startedAt : 0;
        // What the app waits for: streamed models start playing at their
        // first sentence, the others once synthesis ends.
        const uint32_t ttfsMs = modelStreamsPcm(voice.model) && firstAudioMs ? firstAudioMs : totalMs;
        const double audioMs = result.sampleRateHz ? result.frames * 1000.0 / result.sampleRateHz : 0;
        const double rtf = audioMs > 0 ? totalMs / audioMs : 0;
        const double synthRtf = audioMs > 0 ? (totalMs - result.setupMs) / audioMs : 0;
        rows.appendf("%s,%s,%u,%s,%d,%u,%u,%u,%u,%.0f,%.3f,%.3f,%d,%d,%d,%d,%u,%u,%u,%u,%s\n",
                     modelName(voice.model), voice.id, static_cast<unsigned>(p + 1), pathName,
                     result.ok ? 1 : 0, static_cast<unsigned>(firstAudioMs),
                     static_cast<unsigned>(ttfsMs), static_cast<unsigned>(totalMs),
                     static_cast<unsigned>(result.setupMs), audioMs, rtf, synthRtf,
                     kb(baseInternal, minInternal), kb(basePsram, minPsram),
                     kb(baseInternal, heap_caps_get_free_size(kInternal)),
                     kb(basePsram, heap_caps_get_free_size(kPsram)),
                     static_cast<unsigned>(lexiconMs.load()), static_cast<unsigned>(frontendMs.load()),
                     static_cast<unsigned>(refusals.load()),
                     static_cast<unsigned>(smallestRefusal.load()), result.error);

        const uint32_t synthMs = totalMs - result.setupMs;
        if (path == Path::Cold) coldSynthMs = synthMs;
        if (path == Path::Uncached) {
          checks.appendf("sano unpacked weight cache, %s phrase %u: %u ms with it, %u ms without\n",
                         voice.id, static_cast<unsigned>(p + 1), static_cast<unsigned>(coldSynthMs),
                         static_cast<unsigned>(synthMs));
        }
        for (const Reference &reference : kReferences) {
          if (path != Path::Hot || !result.ok || reference.model != voice.model || reference.phrase != p) continue;
          checks.appendf("%s %s phrase %u hot: %u ms, Dec 17 %u ms (%+.1f%%); samples %u, Dec 17 %u; "
                         "internal RAM before: free %u, largest block %u\n",
                         modelName(voice.model), voice.id, static_cast<unsigned>(p + 1),
                         static_cast<unsigned>(totalMs), static_cast<unsigned>(reference.totalMs),
                         100.0 * totalMs / reference.totalMs - 100.0,
                         static_cast<unsigned>(result.frames), static_cast<unsigned>(reference.samples),
                         static_cast<unsigned>(freeInternal), static_cast<unsigned>(largestInternal));
        }
      }
    }
  }
  setLogSink(nullptr, nullptr);
  pcm.clear();
  releaseModelCache();
  uint32_t wrong = 0;
  const double cycles = timeQ4Rows(wrong);
  checks.appendf("Q4_0 row expansion: %.1f cycles per value (about 8 on Dec 17), %u wrong values\n",
                 cycles, static_cast<unsigned>(wrong));
  checks.appendf("Dec 17 internal RAM with the model loaded: Atom free 58676, largest block 34804; "
                 "Chotu free 60772, largest block 38900\n");

  setLine("Test printing to serial...");
  consolePrint("\n[bench] results\n");
  consolePrint(rows.data);
  consolePrint("[bench] checks\n");
  consolePrint(checks.data);
  consolePrint("[bench] end\n");
  psram::release(rows.data); // also holds the checks
  rows = checks = Text{};
  setLine("Test %s: %u/%u runs, see serial", cancelled ? "cancelled" : "done",
          static_cast<unsigned>(index), static_cast<unsigned>(total));
  active = false;
}

} // namespace tts

#endif // ENABLE_TTS_BENCHMARK
