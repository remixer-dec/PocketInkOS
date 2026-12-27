#ifndef TTS_BENCHMARK_H
#define TTS_BENCHMARK_H

#include "tts/inflect_tts_wrapper.h"

#include <atomic>
#include <mutex>
#include <stddef.h>
#include <stdint.h>

#ifndef ENABLE_TTS_BENCHMARK
#define ENABLE_TTS_BENCHMARK 0
#endif

namespace tts {

constexpr bool kBenchmarkEnabled = ENABLE_TTS_BENCHMARK != 0;

#if ENABLE_TTS_BENCHMARK
// Synthesizes three phrases, on its own task and without playing them, with
// one Sano voice per architecture (up to 1M parameters) and one voice each of
// Atom and Chotu. Runs are cold (cached models released first), then hot for
// models that stay loaded (Atom, Chotu); Sano has one more without its cache
// of unpacked weights. One line prints at the start, the report at the end:
// one CSV row per run, and checks of what is known to slow synthesis down.
class Benchmark {
public:
  // Runs with the app's own settings, so results match what SPEAK does. False
  // if already running or the report cannot be allocated.
  bool start(const SynthesisOptions &settings);
  void cancel() { cancelled = true; }
  bool running() const { return active.load(); }
  // A short line for the screen: progress, then the outcome.
  void status(char *out, size_t size) const;

private:
  // PSRAM text, allocated before any measurement.
  struct Text {
    char *data = nullptr;
    size_t length = 0;
    void appendf(const char *format, ...);
  };

  std::atomic<bool> active{false};
  std::atomic<bool> cancelled{false};
  mutable std::mutex lock; // guards line
  char line[64] = "";
  Text rows, checks;
  // Of the current run, read from its synthesis log.
  std::atomic<uint32_t> lexiconMs{0}, frontendMs{0};
  PcmBuffer pcm;
  SynthesisOptions options;

  static void taskEntry(void *user);
  static void readLog(const char *text, void *user);
  static bool shouldCancel(void *user);
  void run();
  void setLine(const char *format, ...);
};
#else
// Stand-in that never runs, so the app needs no conditional code.
class Benchmark {
public:
  bool start(const SynthesisOptions &) { return false; }
  void cancel() {}
  constexpr bool running() const { return false; }
  void status(char *, size_t) const {}
};
#endif

} // namespace tts

#endif
