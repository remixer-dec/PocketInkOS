#!/bin/bash
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BUILD_DIR="$ROOT/build/container-check"
STUBS="$ROOT/tools/container-stubs"
mkdir -p "$BUILD_DIR"

"$ROOT/tools/generate-secrets-header.sh"

TTS_APPS="${ENABLE_TTS:-${WITH_TTS:-0}}"
if [[ "$TTS_APPS" != "0" && "$TTS_APPS" != "1" ]]; then
  printf 'ENABLE_TTS/WITH_TTS must be 0 or 1, got %q\n' "$TTS_APPS" >&2
  exit 1
fi

EXTENDED="${ENABLE_EXTENDED:-0}"
if [[ "$EXTENDED" != "0" && "$EXTENDED" != "1" ]]; then
  printf 'ENABLE_EXTENDED must be 0 or 1, got %q\n' "$EXTENDED" >&2
  exit 1
fi
if [[ "$EXTENDED" != "0" && ! -d "$ROOT/extended" ]]; then
  printf '[container-compile] Extended directory not found; disabling extended edition\n'
  EXTENDED=0
fi

COMMON=(-std=c++20 -Wall -Wextra -Werror -pedantic-errors -fsyntax-only -include "$ROOT/src/sys/arduino_esp32_compat.h" -I"$STUBS" -I"$ROOT/src" -I"$ROOT")
append_tts_define() {
  local name="$1"
  local default_value="$2"
  local value="${!name:-$default_value}"
  if [[ "$value" != "0" && "$value" != "1" ]]; then
    printf '%s must be 0 or 1, got %q\n' "$name" "$value" >&2
    exit 1
  fi
  COMMON+=("-D$name=$value")
  printf -v "$3" '%s' "$value"
}
append_tts_int_define() {
  local name="$1"
  local default_value="$2"
  local value="${!name:-$default_value}"
  if [[ ! "$value" =~ ^[0-9]+$ || "$value" -lt 1 ]]; then
    printf '%s must be a positive integer, got %q\n' "$name" "$value" >&2
    exit 1
  fi
  COMMON+=("-D$name=$value")
  printf -v "$3" '%s' "$value"
}
append_tts_nonnegative_int_define() {
  local name="$1"
  local default_value="$2"
  local value="${!name:-$default_value}"
  if [[ ! "$value" =~ ^[0-9]+$ ]]; then
    printf '%s must be a non-negative integer, got %q\n' "$name" "$value" >&2
    exit 1
  fi
  COMMON+=("-D$name=$value")
  printf -v "$3" '%s' "$value"
}
append_tts_symbol_define() {
  local name="$1"
  local default_value="$2"
  local allowed="$3"
  local value="${!name:-$default_value}"
  if [[ ! "$value" =~ ^[A-Za-z_][A-Za-z0-9_]*$ ]]; then
    printf '%s must be one of [%s], got %q\n' "$name" "$allowed" "$value" >&2
    exit 1
  fi
  case " $allowed " in
    *" $value "*) ;;
    *)
      printf '%s must be one of [%s], got %q\n' "$name" "$allowed" "$value" >&2
      exit 1
      ;;
  esac
  COMMON+=("-D$name=$value")
  printf -v "$4" '%s' "$value"
}
COMMON+=("-DENABLE_TTS=$TTS_APPS")
COMMON+=("-DENABLE_EXTENDED=$EXTENDED")
# Native stack for PocketInkJS scripts in KB; empty keeps the source default.
if [[ ! "${POCKETINKJS_STACK_KB:-}" =~ ^[0-9]*$ ]]; then
  printf 'POCKETINKJS_STACK_KB must be a number, got %q\n' "$POCKETINKJS_STACK_KB" >&2
  exit 1
fi
if [[ -n "${POCKETINKJS_STACK_KB:-}" ]]; then
  COMMON+=("-DPOCKETINKJS_STACK_KB=$POCKETINKJS_STACK_KB")
fi
if [[ "$TTS_APPS" != "0" ]]; then
  COMMON+=(-DLOW_MEMORY_DEVICE -include "$ROOT/src/tts/ggml_config_arduino.h" -I"$ROOT/src/tts/NanoVoice/src" -I"$ROOT/src/tts/NanoVoice/ggml/include" -I"$ROOT/src/tts/NanoVoice/ggml/src" -I"$ROOT/src/tts/NanoVoice/ggml/src/ggml-cpu")
  append_tts_define INFLECT_USE_ESP_DSP_CONTIG 0 INFLECT_DSP_CONTIG
  append_tts_define INFLECT_USE_ESP_DSP_STRIDED 1 INFLECT_DSP_STRIDED
  append_tts_symbol_define INFLECT_VOCODER_BACKEND neural "neural griffin_lim" INFLECT_BACKEND
  append_tts_nonnegative_int_define INFLECT_GRIFFIN_LIM_ITERS 8 INFLECT_GL_ITERS
  append_tts_define INFLECT_PROFILE_ACOUSTIC_OPS 0 INFLECT_ACOUSTIC_PROFILE
  append_tts_define INFLECT_PROFILE_VOCODER_OPS 0 INFLECT_VOCODER_PROFILE
  append_tts_define INFLECT_PROFILE_VOCODER_DETAIL 0 INFLECT_VOCODER_DETAIL
  append_tts_define INFLECT_ACOUSTIC_SKIP_POSTNET 0 INFLECT_SKIP_POSTNET
  append_tts_define ENABLE_TTS_BENCHMARK 0 TTS_BENCHMARK
  printf '[container-compile] TTS enabled: low_memory=1 esp_dsp_contig=%s esp_dsp_strided=%s backend=%s griffin_lim_iters=%s\n' \
    "$INFLECT_DSP_CONTIG" \
    "$INFLECT_DSP_STRIDED" \
    "$INFLECT_BACKEND" \
    "$INFLECT_GL_ITERS"
  printf '[container-compile] TTS profiling: acoustic=%s vocoder=%s acoustic_skip_postnet=%s benchmark=%s\n' \
    "$INFLECT_ACOUSTIC_PROFILE" \
    "$INFLECT_VOCODER_PROFILE" \
    "$INFLECT_SKIP_POSTNET" \
    "$TTS_BENCHMARK"
else
  printf '[container-compile] TTS disabled; set ENABLE_TTS=1 or WITH_TTS=1 to include it\n'
fi
if [[ "$EXTENDED" != "0" ]]; then
  printf '[container-compile] Extended edition enabled\n'
else
  printf '[container-compile] Extended edition disabled; set ENABLE_EXTENDED=1 to include it\n'
fi
NETWORK_APPS="${ENABLE_NETWORK_APPS:-1}"
if [[ "$NETWORK_APPS" != "0" ]]; then
  COMMON+=(-DENABLE_NETWORK_APPS=1)
else
  COMMON+=(-DENABLE_NETWORK_APPS=0)
fi

FILES=( \
  "$ROOT/src/sys/app_display.cpp" \
  "$ROOT/src/sys/app_config.cpp" \
  "$ROOT/src/sys/agentfiesta/openai_transport.cpp" \
  "$ROOT/src/sys/agentfiesta/feed_store.cpp" \
  "$ROOT/src/sys/agentfiesta/chat_completion.cpp" \
  "$ROOT/src/sys/agentfiesta/agentfiesta.cpp" \
  "$ROOT/src/net/network_stack.cpp" \
  "$ROOT/src/net/network_interface.cpp" \
  "$ROOT/src/net/network_config.cpp" \
  "$ROOT/src/net/http_connect_protocol.cpp" \
  "$ROOT/src/net/socks5_protocol.cpp" \
  "$ROOT/src/net/transparent_proxy_packet.cpp" \
  "$ROOT/src/net/http/http_parser.cpp" \
  "$ROOT/src/net/http/http_server.cpp" \
  "$ROOT/src/sys/ext_app_api/app_api.cpp" \
  "$ROOT/src/sys/ext_app_api/service_utils.cpp" \
  "$ROOT/src/sys/ext_app_api/permission_service.cpp" \
  "$ROOT/src/sys/ext_app_api/file_service.cpp" \
  "$ROOT/src/sys/ext_app_api/http_service.cpp" \
  "$ROOT/src/sys/ext_app_api/modal_service.cpp" \
  "$ROOT/src/sys/ext_app_api/audio_capture_service.cpp" \
  "$ROOT/src/sys/ext_app_api/audio_service.cpp" \
  "$ROOT/src/sys/services/connectivity_service.cpp" \
  "$ROOT/src/sys/drivers/epaper_driver_bsp.cpp" \
  "$ROOT/src/sys/audio/audio_capture.cpp" \
  "$ROOT/src/sys/audio/wav_encoder.cpp" \
  "$ROOT/src/sys/audio/audio_decode_queue.cpp" \
  "$ROOT/src/sys/audio/audio_playback_renderer.cpp" \
  "$ROOT/src/sys/audio/audio_power.cpp" \
  "$ROOT/src/sys/audio/notification_sound.cpp" \
  "$ROOT/src/sys/drivers/shared_i2c_bus.cpp" \
  "$ROOT/src/sys/drivers/touch_controller.cpp" \
  "$ROOT/src/sys/drivers/environment_sensors.cpp" \
  "$ROOT/src/sys/drivers/power_hardware.cpp" \
  "$ROOT/src/sys/drivers/ulp_clock.cpp" \
  "$ROOT/src/sys/drivers/sd_card.cpp" \
  "$ROOT/src/sys/builtin_apps.cpp" \
  "$ROOT/src/netapps/ai_app.cpp" \
  "$ROOT/src/apps/alarm_app.cpp" \
  "$ROOT/src/apps/calendar_app.cpp" \
  "$ROOT/src/apps/calculator_app.cpp" \
  "$ROOT/src/games/chess_app.cpp" \
  "$ROOT/src/apps/contact_links_app.cpp" \
  "$ROOT/src/sys/config.cpp" \
  "$ROOT/src/sys/debug_logging.cpp" \
  "$ROOT/src/apps/deghost_app.cpp" \
  "$ROOT/src/fs/file_provider.cpp" \
  "$ROOT/src/fs/file_viewer_registry.cpp" \
  "$ROOT/src/fs/providers/pink_audio_file_viewer.cpp" \
  "$ROOT/src/fs/providers/hex_file_viewer.cpp" \
  "$ROOT/src/fs/providers/epub_file_viewer.cpp" \
  "$ROOT/src/fs/providers/midi_file_viewer.cpp" \
  "$ROOT/src/fs/providers/resonatto/remidi_synth.cpp" \
  "$ROOT/src/fs/providers/pdf_file_viewer.cpp" \
  "$ROOT/src/fs/artwork_decode_worker.cpp" \
  "$ROOT/src/fs/image_render_cache.cpp" \
  "$ROOT/src/fs/providers/image_file_viewer.cpp" \
  "$ROOT/src/fs/providers/svg_file_viewer.cpp" \
  "$ROOT/src/fs/providers/text_file_viewer.cpp" \
  "$ROOT/src/apps/files_app.cpp" \
  "$ROOT/src/sys/services/battery_monitor.cpp" \
  "$ROOT/src/games/cube_app.cpp" \
  "$ROOT/src/sys/services/device_controls.cpp" \
  "$ROOT/src/sys/services/device_clock.cpp" \
  "$ROOT/src/sys/services/environment_monitor.cpp" \
  "$ROOT/src/sys/services/lockscreen_content.cpp" \
  "$ROOT/src/sys/services/lockscreen_guard.cpp" \
  "$ROOT/src/sys/drivers/pcf85063_clock.cpp" \
  "$ROOT/src/sys/pink_executable.cpp" \
  "$ROOT/src/sys/pink_codec.cpp" \
  "$ROOT/src/sys/pink_periodic_tasks.cpp" \
  "$ROOT/src/sys/pocketinkjs_app.cpp" \
  "$ROOT/src/sys/services/power_control.cpp" \
  "$ROOT/src/sys/periodic_tasks.cpp" \
  "$ROOT/src/sys/services/periodic_wake_service.cpp" \
  "$ROOT/src/sys/services/system_stage_service.cpp" \
  "$ROOT/src/sys/rtc_context.cpp" \
  "$ROOT/src/sys/services/sd_storage.cpp" \
  "$ROOT/src/sys/system_fonts.cpp" \
  "$ROOT/src/ui/inkfont/inkfont.cpp" \
  "$ROOT/src/ui/inkfont/inkfont_system.cpp" \
  "$ROOT/src/ui/inkfont/inkshape.cpp" \
  "$ROOT/src/ui/inkfont/inktext.cpp" \
  "$ROOT/src/shell/screenshot.cpp" \
  "$ROOT/src/shell/wallpaper.cpp" \
  "$ROOT/src/sys/video/avi_encoder.cpp" \
  "$ROOT/src/sys/video/record.cpp" \
  "$ROOT/src/sys/sleep_clock_context.cpp" \
  "$ROOT/src/sys/wake_trace.cpp" \
  "$ROOT/src/games/hangman_app.cpp" \
  "$ROOT/src/shell/shell_buttons.cpp" \
  "$ROOT/src/ui/components/audio_player_component.cpp" \
  "$ROOT/src/ui/components/chart_component.cpp" \
  "$ROOT/src/ui/components/network_settings_component.cpp" \
  "$ROOT/src/ui/components/date_time_picker_component.cpp" \
  "$ROOT/src/ui/components/file_picker_component.cpp" \
  "$ROOT/src/games/minesweeper_app.cpp" \
  "$ROOT/src/apps/paint_app.cpp" \
  "$ROOT/src/ui/qwerty_zoom/qwerty_zoom_keyboard_component.cpp" \
  "$ROOT/src/apps/qr_app.cpp" \
  "$ROOT/src/apps/settings_app.cpp" \
  "$ROOT/src/apps/gfx_app.cpp" \
  "$ROOT/src/shell/shell_home_layout.cpp" \
  "$ROOT/src/shell/shell_lockscreen_layout.cpp" \
  "$ROOT/src/shell/shell_menu_layout.cpp" \
  "$ROOT/src/shell/shell_dialog_layout.cpp" \
  "$ROOT/src/shell/toast.cpp" \
  "$ROOT/src/shell/shell_controller.cpp" \
  "$ROOT/src/shell/quick_settings.cpp" \
  "$ROOT/src/sys/drivers/hw_button.cpp" \
  "$ROOT/src/ui/components/touch_button.cpp" \
  "$ROOT/src/ui/system_qr.cpp" \
  "$ROOT/src/ui/status_bar.cpp" \
  "$ROOT/src/games/sudoku_app.cpp" \
  "$ROOT/src/ui/components/t9_keyboard_component.cpp" \
  "$ROOT/src/ui/text_input_controller.cpp" \
  "$ROOT/src/ui/remote_text_input.cpp" \
  "$ROOT/src/games/tictactoe_app.cpp" \
  "$ROOT/src/sys/services/touch_input.cpp" \
  "$ROOT/src/sys/drivers/usb_status.cpp" \
  "$ROOT/src/sys/services/time_sync.cpp" \
  "$ROOT/src/sys/services/wifi_manager.cpp" \
  "$ROOT/src/games/wordle_app.cpp")

if [[ "$NETWORK_APPS" != "0" ]]; then
  FILES+=( \
    "$ROOT/src/net/dns_message.cpp" \
    "$ROOT/src/net/dns_forwarder.cpp" \
    "$ROOT/src/net/ftp_server.cpp" \
    "$ROOT/src/net/network_services.cpp" \
    "$ROOT/src/net/socks5_tether.cpp" \
    "$ROOT/src/net/share_paths.cpp" \
    "$ROOT/src/net/web_service.cpp" \
    "$ROOT/src/netapps/currency_exchange_app.cpp" \
    "$ROOT/src/netapps/hn_app.cpp" \
    "$ROOT/src/netapps/lightweight_json_parser.cpp" \
    "$ROOT/src/netapps/post_feed.cpp" \
    "$ROOT/src/netapps/reddit_app.cpp" \
    "$ROOT/src/netapps/weather_app.cpp" \
    "$ROOT/src/netapps/wifi_app.cpp")
fi

if [[ "$TTS_APPS" != "0" ]]; then
  FILES+=( \
    "$ROOT/src/apps/tts_app.cpp" \
    "$ROOT/src/tts/ggml_backend_registry_esp32.cpp" \
    "$ROOT/src/tts/tts_wrapper.cpp" \
    "$ROOT/src/tts/tts_benchmark.cpp" \
    "$ROOT/src/tts/tts_ggml_psram_buffer.cpp" \
    "$ROOT/src/tts/NanoVoice/src/atom_model.cpp" \
    "$ROOT/src/tts/NanoVoice/src/atom_frontend.cpp" \
    "$ROOT/src/tts/NanoVoice/src/atom_synthesizer.cpp" \
    "$ROOT/src/tts/NanoVoice/src/atom_dsp.cpp" \
    "$ROOT/src/tts/NanoVoice/src/atom_dsp_fast.cpp" \
    "$ROOT/src/tts/NanoVoice/src/atom_dsp_kernels.c" \
    "$ROOT/src/tts/NanoVoice/src/chotu_model.cpp" \
    "$ROOT/src/tts/NanoVoice/src/chotu_synthesizer.cpp" \
    "$ROOT/src/tts/NanoVoice/src/synthesizer.cpp" \
    "$ROOT/src/tts/NanoVoice/src/griffin_lim_vocoder.cpp" \
    "$ROOT/src/tts/NanoVoice/src/model_loader.cpp" \
    "$ROOT/src/tts/NanoVoice/src/acoustic_model.cpp" \
    "$ROOT/src/tts/NanoVoice/src/vocoder_model.cpp" \
    "$ROOT/src/tts/NanoVoice/src/text_frontend.cpp" \
    "$ROOT/src/tts/NanoVoice/src/v2_symbols.cpp" \
    "$ROOT/src/tts/NanoVoice/src/v2_frontend.cpp" \
    "$ROOT/src/tts/NanoVoice/src/v2_model.cpp" \
    "$ROOT/src/tts/NanoVoice/src/sano_frontend.cpp" \
    "$ROOT/src/tts/NanoVoice/src/ruleset_lexicon.cpp" \
    "$ROOT/src/tts/NanoVoice/src/sano_model.cpp" \
    "$ROOT/src/tts/NanoVoice/src/sano_dsp.cpp" \
    "$ROOT/src/tts/NanoVoice/src/model_discovery.cpp" \
    "$ROOT/src/tts/NanoVoice/src/sano_conv.cpp" \
    "$ROOT/src/tts/NanoVoice/src/sano_piper_decoder.cpp")
fi

if [[ "$EXTENDED" != "0" ]]; then
  FILES+=( \
    "$ROOT/src/sys/audio/audio.cpp" \
    "$ROOT/src/fs/providers/audio_file_viewer.cpp")
fi

gcc -std=gnu11 -Wall -Wextra -Werror "$ROOT/tools/ulp-clock-test.c" \
  -o "$BUILD_DIR/ulp-clock-test"
"$BUILD_DIR/ulp-clock-test"

for file in "${FILES[@]}"; do
  g++ "${COMMON[@]}" "$file"
done

cp "$ROOT/src/src.ino" "$BUILD_DIR/src_ino.cpp"
g++ "${COMMON[@]}" "$BUILD_DIR/src_ino.cpp"

# Native numerical/memory regression checks; firmware syntax checks above still
# use the same container stubs and never require installing the Arduino IDE.
if [[ "${INFLECT_SANO_TESTS:-0}" == "1" ]]; then
  SANO_ROOT="$ROOT/src/tts/NanoVoice"
  BUILD_DIR="$BUILD_DIR/sano-tests" LOW_MEMORY_DEVICE=1 \
    bash "$SANO_ROOT/tools/build.sh"
  "$BUILD_DIR/sano-tests/test-sano-pipeline"
  g++ -std=c++17 -O2 -I"$SANO_ROOT/src" \
    "$SANO_ROOT/tests/test_sano_frontend.cpp" "$SANO_ROOT/src/sano_frontend.cpp" \
    "$SANO_ROOT/src/ruleset_lexicon.cpp" \
    "$SANO_ROOT/src/v2_frontend.cpp" "$SANO_ROOT/src/v2_symbols.cpp" \
    -o "$BUILD_DIR/sano-tests/test-sano-frontend"
  "$BUILD_DIR/sano-tests/test-sano-frontend"
  g++ -std=c++17 -O2 -I"$SANO_ROOT/src" \
    "$SANO_ROOT/tests/test_sano_rounding.cpp" -o "$BUILD_DIR/sano-tests/test-sano-rounding"
  "$BUILD_DIR/sano-tests/test-sano-rounding"
  g++ -std=c++17 -O2 -I"$SANO_ROOT/src" \
    "$SANO_ROOT/tests/test_vocoder_quant_math.cpp" -o "$BUILD_DIR/sano-tests/test-vocoder-quant-math"
  "$BUILD_DIR/sano-tests/test-vocoder-quant-math"
fi
