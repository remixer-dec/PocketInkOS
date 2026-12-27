#pragma once
#include <cstdint>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <string>
#include <cstdlib>
#define HIGH 1
#define LOW 0
#define OUTPUT 1
#define INPUT 0
#define INPUT_PULLUP 2
#define INPUT_PULLDOWN 3
#define FALLING 2
#define IRAM_ATTR
#define PROGMEM
#define GPIO_NUM_0 0
#define GPIO_NUM_18 18
using gpio_num_t = int;
class String {
  std::string s;
public:
  String() = default;
  String(const char *v): s(v ? v : "") {}
  String(const std::string &v): s(v) {}
  size_t length() const { return s.length(); }
  String substring(size_t from) const { return from < s.size() ? s.substr(from) : ""; }
  void remove(size_t pos) { if (pos < s.size()) s.erase(pos); }
  const char *c_str() const { return s.c_str(); }
  String &operator+=(char c) { s += c; return *this; }
  operator const char *() const { return s.c_str(); }
};
struct SerialStub {
  void begin(int) {}
  void println(const char *) {}
  void println(const String &) {}
  void println(int) {}
  void println(unsigned int) {}
  void println(unsigned char) {}
  void print(const char *) {}
  void print(const String &) {}
  void print(int) {}
  void printf(const char *, ...) {}
  void flush() {}
  explicit operator bool() const { return true; }
};
inline SerialStub Serial;
#define SET_LOOP_TASK_STACK_SIZE(bytes) static_assert((bytes) > 0)
struct ESPStub {
  void restart() {}
  uint32_t getFreeHeap() { return 256 * 1024; }
  uint32_t getMinFreeHeap() { return 200 * 1024; }
  uint32_t getMaxAllocHeap() { return 128 * 1024; }
  uint32_t getPsramSize() { return 0; }
};
inline ESPStub ESP;
inline uint32_t getCpuFrequencyMhz() { return 240; }
inline void delay(unsigned long) {}
inline void delayMicroseconds(unsigned int) {}
inline unsigned long millis() { static unsigned long t = 0; return t += 16; }
inline unsigned long micros() { static unsigned long t = 0; return t += 16000; }
inline void randomSeed(unsigned long seed) { srand(seed); }
inline long random(long max) { return max > 0 ? rand() % max : 0; }
inline void pinMode(int, int) {}
inline void digitalWrite(int, int) {}
inline int analogRead(int) { return 0; }
inline int digitalPinToInterrupt(int pin) { return pin; }
inline void attachInterrupt(int, void (*)(), int) {}
inline int digitalRead(int) { return HIGH; }
