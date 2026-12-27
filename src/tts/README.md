# TTS Integration

This directory contains the firmware-side TTS integration. The NanoVoice runtime is kept as a submodule at `src/tts/NanoVoice`.

## Submodules

Initialize the TTS runtime and its nested GGML submodule recursively:

```bash
git submodule update --init --recursive src/tts/NanoVoice
```

NanoVoice carries local GGML patches under `src/tts/NanoVoice/patches/ggml/`. If `ggml` is reset or freshly initialized without those patches, reapply them from the NanoVoice directory:

```bash
cd src/tts/NanoVoice
git -C ggml apply ../patches/ggml/*.patch
```

## Build

TTS is optional. Enable it explicitly:

```bash
ENABLE_TTS=1 bin/app.sh
```

Container syntax check:

```bash
ENABLE_TTS=1 tools/container-compile.sh
```

## Runtime Assets

Models are discovered under `/sdcard/tts`; see [Voices](#voices) for the
rules and an example layout. With the model set to auto, the first family with
a complete model is used, in the order V2, V1, Sano, Atom, Chotu. Installing
both Nano and Micro V2 makes each a selectable voice.

`cmudict.bin` is the compiled pronunciation dictionary. `cmudict.idx` is its index file and is required for fast dictionary initialization.

## Build Flags

Default TTS flags are set by `bin/app.sh` and `tools/container-compile.sh`:

```text
LOW_MEMORY_DEVICE=1
INFLECT_USE_ESP_DSP_CONTIG=0
INFLECT_USE_ESP_DSP_STRIDED=1
INFLECT_VOCODER_BACKEND=neural
INFLECT_GRIFFIN_LIM_ITERS=8
INFLECT_PROFILE_ACOUSTIC_OPS=0
INFLECT_PROFILE_VOCODER_OPS=0
INFLECT_ACOUSTIC_SKIP_POSTNET=0
ENABLE_TTS_BENCHMARK=0
```

The `INFLECT_*` flags are read by NanoVoice under these names. They tune its
Inflect V1 code; V2 shares the vocoder part.

`ENABLE_TTS_BENCHMARK=1` adds a TEST button to the TTS screen that times the
installed voices and prints a report over serial.

The low-memory build always enables resblock im2col, packed quantized dot
products with cached scales, and the ESP32-S3 S8 SIMD kernel. Set any flag
listed above in the environment before running the build script to override
its default.

## Measured Performance

Measurements are from ESP32-S3 low-memory builds using the one-word `hey` test.

| Build / path | Total time | Notes |
| --- | ---: | --- |
| Early neural baseline | >10 min | Initial working path before ESP32-specific optimization. |
| Neural, before `cmudict.idx` | +22 s load overhead | Dictionary load dominated startup. |
| Neural, with `cmudict.idx` | ~0.95 s dictionary load | Current indexed path. |
| Neural, scalar dot product | ~117 s | Correct audio, slower than ESP-DSP path. |
| Neural, ESP-DSP strided dot product | ~104 s | Stable speedup over scalar. |
| Neural, corrected acoustic duration | ~75 s | 46 length-regulated frames. |
| Griffin-Lim backend | ~10.7 s | Faster backend with lower audio quality than neural vocoder. |

The neural backend is the quality path. Griffin-Lim is used for lower-latency testing and does not load the vocoder model.
The control logic was implemented in [TTS app](https://github.com/remixer-dec/PocketInkOS/blob/master/src/apps/tts_app.cpp)

## Voices

Models are found by walking `/sdcard/tts` and up to three folders below it,
so file and folder names are free. Each `.gguf` is recognized by its
architecture and takes the nearest lexicon of its kind (`.nvl`, or `.bin` for
V2 and V1's cmudict, each checked by magic)
and, for V1, the nearest vocoder; nearest means sharing the deepest folder.
For example:

```text
/sdcard/tts/InflectV1/acoustic/inflect_acoustic_q4_0_E.gguf
/sdcard/tts/InflectV1/vocoder/inflect_vocoder_q4_0_E.gguf
/sdcard/tts/InflectV1/cmudict.bin
/sdcard/tts/InflectAtomV3/model.gguf
/sdcard/tts/InflectAtomV3/lexicon.nvl        (also used by Chotu below)
/sdcard/tts/ChotuV03/model.gguf
/sdcard/tts/Sano/amy/model.gguf              -> amy
/sdcard/tts/Sano/amy/lexicon.nvl
/sdcard/tts/Sano/ru/ru-irina-nano.gguf       -> ru-irina-nano
/sdcard/tts/Sano/ru/ru-irina-1p57m.gguf      -> ru-irina-1p57m
/sdcard/tts/Sano/ru/ru.nvl
```

A model is named after its folder when it is the only model there, otherwise
after its file. Atom and Chotu voices are their speakers; for V1, V2 and Sano
each model is a voice, and the first in name order is the default.

The TTS screen lists these voices and uses the backend button as the voice
selector for models without a selectable vocoder backend. V1 and fixed-voice
models continue to use their existing settings and resolve to `default` when no
voice is available.
