#include "ui/remote_text_input.h"

#include <atomic>
#include <cstring>

namespace {

struct State {
  void *owner = nullptr;
  char *buffer = nullptr;
  size_t capacity = 0;
  bool changed = false;
};

State state;
std::atomic_flag stateLock = ATOMIC_FLAG_INIT;

class Guard {
public:
  Guard() {
    while (stateLock.test_and_set(std::memory_order_acquire)) {
    }
  }
  ~Guard() { stateLock.clear(std::memory_order_release); }
};

bool validText(const char *text, size_t length) {
  if (text == nullptr) {
    return length == 0;
  }
  for (size_t i = 0; i < length; i++) {
    const unsigned char c = static_cast<unsigned char>(text[i]);
    if (c == 0 || c == 0x7fU || (c < 0x20U && c != '\t')) {
      return false;
    }
  }
  return true;
}

} // namespace

bool remoteTextInputRegister(void *owner, char *buffer, size_t capacity) {
  if (owner == nullptr || buffer == nullptr || capacity < 2) {
    return false;
  }
  Guard guard;
  state = {owner, buffer, capacity, false};
  buffer[capacity - 1U] = '\0';
  return true;
}

void remoteTextInputUnregister(void *owner) {
  Guard guard;
  if (owner == state.owner) {
    state = {};
  }
}

bool remoteTextInputActive() {
  Guard guard;
  return state.owner != nullptr && state.buffer != nullptr &&
         state.capacity >= 2;
}

size_t remoteTextInputCapacity() {
  Guard guard;
  return state.capacity > 0 ? state.capacity - 1U : 0;
}

bool remoteTextInputReplace(const char *text, size_t length) {
  Guard guard;
  if (state.owner == nullptr || state.buffer == nullptr ||
      state.capacity < 2 || length >= state.capacity ||
      !validText(text, length)) {
    return false;
  }
  if (length > 0) {
    memcpy(state.buffer, text, length);
  }
  state.buffer[length] = '\0';
  state.changed = true;
  return true;
}

bool remoteTextInputTakeChanged(void *owner) {
  Guard guard;
  if (owner != state.owner || !state.changed) {
    return false;
  }
  state.changed = false;
  return true;
}
