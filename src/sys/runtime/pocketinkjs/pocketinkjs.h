#ifndef POCKETINKJS_H
#define POCKETINKJS_H

// PocketInkJS is a deliberately small JavaScript subset for embedded applications.
// The interpreter owns no memory: all bindings, GC metadata, strings, objects,
// arrays, Sets, and functions live in the caller-provided workspace.
// PocketInkJS is distributed as a part of PocketInkOS (https://github.com/remixer-dec/PocketInkOS)
// under CC BY-NC-SA 4.0 License: https://creativecommons.org/licenses/by-nc-sa/4.0

#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>

namespace PocketInkJS {

/// Compact NaN-boxed JavaScript value; only Runtime should interpret its bits.
struct Value {
  uint64_t bits = 0;
};

/// Public type categories returned by Runtime::typeOf().
enum class ValueType : uint8_t {
  Undefined,
  Null,
  Boolean,
  Number,
  String,
  Object,
  Array,
  Set,
  Promise,
  Function,
};

/// Non-owning UTF-8 byte span into runtime-managed string storage.
struct StringView {
  const char *data = nullptr;
  size_t size = 0;
};

/// Stable numeric script error code used where retaining messages is too costly.
enum class ErrorCode : uint8_t {};

/// Formats a numeric error as the fixed-width string E000 through E255.
inline void formatErrorCode(ErrorCode code, char *out) {
  const uint8_t value = static_cast<uint8_t>(code);
  out[0] = 'E';
  out[1] = static_cast<char>('0' + value / 100U);
  out[2] = static_cast<char>('0' + (value / 10U) % 10U);
  out[3] = static_cast<char>('0' + value % 10U);
  out[4] = '\0';
}

class Runtime;
/// Host callback installed as a JavaScript global function.
using NativeFunction = Value (*)(Runtime &runtime, const Value *args,
                                 size_t argc, void *userData);
/// Host callback installed as a method and given its JavaScript receiver.
using NativeMethodFunction = Value (*)(Runtime &runtime, Value receiver,
                                       const Value *args, size_t argc,
                                       void *userData);
/// Optional host JSON parser used to avoid duplicating a parser in the runtime.
using JsonParseFunction = Value (*)(Runtime &runtime, StringView json,
                                    void *userData);
/// Hook that lets the host advance platform work while awaiting a promise.
using AwaitPendingFunction = bool (*)(Runtime &runtime, Value promise,
                                      void *userData);
/// Resolves a module request to one canonical, null-terminated path.
using ResolveModuleFunction = bool (*)(const char *importerPath,
                                       const char *request,
                                       char *resolvedPath, size_t capacity,
                                       void *userData);
/// Queries or reads one module. A null output queries the required byte count.
using ReadModuleFunction = bool (*)(const char *resolvedPath, char *output,
                                    size_t *inOutBytes, void *userData);

/// Observable lifecycle of a JavaScript promise.
enum class PromiseState : uint8_t { Pending, Fulfilled, Rejected };

/// Index of a host-retained GC root; release it when the host no longer needs it.
using RootHandle = uint16_t;
/// Sentinel returned when no host root slot is available.
static constexpr RootHandle kInvalidRoot = UINT16_MAX;

/// Highest usable value of Options::maxCallArguments.
static constexpr size_t kMaxArguments = 24;

/// Fixed capacity limits and optional platform hooks for one Runtime instance.
struct Options {
  /// Maximum simultaneous lexical/global bindings.
  uint16_t maxBindings = 160;
  /// Maximum registered host functions and methods.
  uint16_t maxNatives = 48;
  /// Maximum values protected transiently during nested runtime operations.
  uint16_t maxTemporaryRoots = 48;
  /// Maximum values retained explicitly by host code.
  uint16_t maxHostRoots = 32;
  /// Maximum object offsets held by one garbage-collection traversal.
  uint16_t maxGcWork = 256;
  /// Maximum cached lexer tokens; rounded down to a power of two. Zero disables
  /// caching. Entries live in the caller-owned workspace, not internal RAM.
  uint16_t maxCachedTokens = 128;
  /// Maximum remembered block ends, which let skipped code be stepped over
  /// without parsing it again; rounded down to a power of two. Zero disables
  /// this. Entries take 12 bytes each in the caller-owned workspace.
  uint16_t maxSkipSpans = 64;
  /// Maximum nested JavaScript/native calls.
  uint8_t maxCallDepth = 12;
  /// Maximum arguments accepted by one call expression.
  uint8_t maxCallArguments = 16;
  /// Maximum cached modules, including the entry module.
  uint8_t maxModules = 16;
  /// Maximum nested parser structures within one script call.
  uint8_t maxParseDepth = 32;
  /// Native stack one top-level execution may use before nesting fails with a
  /// script error. Zero leaves only the call and parse depth limits.
  uint32_t maxNativeStackBytes = 256U * 1024U;
  /// Bytes allocated between garbage collections. Collection happens earlier
  /// when free memory is short, and after every top-level evaluation.
  uint32_t maxGarbageBytes = 32U * 1024U;
  /// Instruction budget reset for each top-level execution.
  uint32_t maxSteps = 120000;
  /// Maximum source bytes accepted for one imported module.
  uint32_t maxModuleSourceBytes = 32U * 1024U;
  /// Maximum combined source bytes retained for imported modules.
  uint32_t maxImportedSourceBytes = 48U * 1024U;
  /// Optional host monotonic/wall-clock provider used by Date.
  int64_t (*nowMilliseconds)(void *userData) = nullptr;
  /// Opaque context passed to nowMilliseconds.
  void *nowUserData = nullptr;
  /// Optional JSON parsing hook.
  JsonParseFunction jsonParse = nullptr;
  /// Opaque context passed to jsonParse.
  void *jsonUserData = nullptr;
  /// Optional hook used to advance host work while await is pending.
  AwaitPendingFunction awaitPending = nullptr;
  /// Opaque context passed to awaitPending.
  void *awaitUserData = nullptr;
  /// Optional module path resolver used by require/import.
  ResolveModuleFunction resolveModule = nullptr;
  /// Optional direct module reader used by require/import.
  ReadModuleFunction readModule = nullptr;
  /// Opaque context passed to both module callbacks.
  void *moduleUserData = nullptr;
};

/// Last script failure with location and a bounded source excerpt.
struct Error {
  /// Bounded human-readable failure message.
  char message[96] = {};
  /// Bounded copy of the source line containing the failure.
  char sourceLine[160] = {};
  /// One-based source line number.
  uint32_t line = 0;
  /// One-based byte column in the complete source.
  uint32_t column = 0;
  /// Byte column of the marker within sourceLine.
  uint16_t sourceColumn = 0;
};

/// Outcome and resulting value from evaluation or a function call.
struct RunResult {
  /// True when execution completed without a script/runtime error.
  bool ok = false;
  /// Completion value, or undefined when ok is false.
  Value value = {};
};

/// Current and peak use of the caller-owned runtime workspace.
struct MemoryStats {
  /// Total bytes supplied by the host.
  size_t workspaceBytes = 0;
  /// Bytes reserved for bindings, roots, and GC work tables.
  size_t metadataBytes = 0;
  /// Bytes remaining for runtime heap blocks after metadata.
  size_t heapBytes = 0;
  /// Bytes currently occupied by live or not-yet-collected heap blocks.
  size_t heapUsedBytes = 0;
  /// Currently unused heap bytes.
  size_t heapFreeBytes = 0;
  /// Highest observed heap use since construction.
  size_t peakHeapUsedBytes = 0;
  /// Number of active global and lexical bindings.
  size_t bindingCount = 0;
};

/// C callback facade for temporary memory borrowed from a runtime workspace.
struct ScratchAllocator {
  /// Opaque lease context passed to every callback.
  void *context = nullptr;
  /// Allocates aligned temporary bytes from the active lease.
  void *(*allocate)(void *context, size_t bytes, size_t alignment) = nullptr;
  /// Releases a prior scratch allocation early.
  void (*release)(void *context, void *memory) = nullptr;
  /// Reports currently available scratch capacity.
  size_t (*available)(void *context) = nullptr;
};

namespace detail {

enum class Tag : uint8_t {
  NumberNaN = 0,
  Undefined = 1,
  Null = 2,
  Boolean = 3,
  String = 4,
  Object = 5,
  Array = 6,
  Set = 7,
  Function = 8,
  Native = 9,
  BuiltinFunction = 10,
  BuiltinObject = 11,
  Source = 12,
  Promise = 13,
  NativeMethod = 14,
  Resolver = 15,
  Date = 16,
  Error = 17,
  TypedArray = 18,
  Map = 19,
  // Internal: found only inside variables and properties, never handed out.
  Cell = 20,          // Variable shared with a closure.
  // let, const, class or function before its declaration. As `this`: the
  // offset + 1 of the object that super() is going to initialise.
  Uninitialized = 21,
  Super = 22,         // `super` of the method whose home object it names.
  Accessor = 23,      // Property with a getter or setter.
};

static constexpr uint64_t kBoxMask = UINT64_C(0x7ff8000000000000);
static constexpr uint64_t kPayloadMask = UINT64_C(0x00000fffffffffff);
static constexpr uint8_t kTagShift = 44;

// Ordinary doubles stay unmodified. Quiet-NaN space stores a 7-bit type and a
// 44-bit payload, keeping every runtime value at eight bytes without unions of
// pointer-sized C++ objects.

inline Value boxed(Tag tag, uint64_t payload = 0) {
  return Value{kBoxMask | (static_cast<uint64_t>(tag) << kTagShift) |
               (payload & kPayloadMask)};
}

inline bool isBoxed(Value value) {
  return (value.bits & kBoxMask) == kBoxMask;
}

inline Tag tagOf(Value value) {
  if (!isBoxed(value)) {
    return Tag::NumberNaN;
  }
  return static_cast<Tag>((value.bits >> kTagShift) & 0x7fU);
}

inline uint64_t payloadOf(Value value) { return value.bits & kPayloadMask; }

// Signed, so that negative numbers do not take the slow path either.
inline bool isInternal(Value value) {
  return static_cast<int64_t>(value.bits) >=
         static_cast<int64_t>(kBoxMask |
                              (static_cast<uint64_t>(Tag::Cell) << kTagShift));
}

inline Value number(double numberValue) {
  Value result;
  std::memcpy(&result.bits, &numberValue, sizeof(result.bits));
  if (isBoxed(result)) {
    return boxed(Tag::NumberNaN);
  }
  return result;
}

inline double numberOf(Value value) {
  if (isBoxed(value)) {
    return std::numeric_limits<double>::quiet_NaN();
  }
  double result = 0;
  std::memcpy(&result, &value.bits, sizeof(result));
  return result;
}

inline size_t align8(size_t value) { return (value + 7U) & ~size_t(7U); }

inline int hexDigit(char c) {
  if (c >= '0' && c <= '9')
    return c - '0';
  if (c >= 'a' && c <= 'f')
    return c - 'a' + 10;
  if (c >= 'A' && c <= 'F')
    return c - 'A' + 10;
  return -1;
}

inline void appendUtf8(uint32_t code, char *out, size_t &written) {
  if (code > 0x10ffffU || (code >= 0xd800U && code < 0xe000U))
    code = 0xfffdU; // A lone surrogate has no UTF-8 form.
  if (code <= 0x7fU) {
    out[written++] = static_cast<char>(code);
    return;
  }
  if (code <= 0x7ffU) {
    out[written++] = static_cast<char>(0xc0U | (code >> 6U));
  } else {
    if (code <= 0xffffU) {
      out[written++] = static_cast<char>(0xe0U | (code >> 12U));
    } else {
      out[written++] = static_cast<char>(0xf0U | (code >> 18U));
      out[written++] = static_cast<char>(0x80U | ((code >> 12U) & 0x3fU));
    }
    out[written++] = static_cast<char>(0x80U | ((code >> 6U) & 0x3fU));
  }
  out[written++] = static_cast<char>(0x80U | (code & 0x3fU));
}

/// Decodes the escape whose four hex digits start at text[position], joining a
/// UTF-16 surrogate pair into one character. Writes up to four UTF-8 bytes and
/// moves position past the escape; returns false when it is malformed.
inline bool decodeUnicodeEscape(const char *text, size_t &position, size_t end,
                                char *out, size_t &written) {
  auto unit = [text, end](size_t at, uint32_t &value) {
    if (at > end || end - at < 4U)
      return false;
    value = 0;
    for (size_t i = at; i < at + 4U; i++) {
      const int digit = hexDigit(text[i]);
      if (digit < 0)
        return false;
      value = value * 16U + static_cast<uint32_t>(digit);
    }
    return true;
  };
  uint32_t code = 0;
  if (!unit(position, code))
    return false;
  position += 4U;
  uint32_t low = 0;
  if (code >= 0xd800U && code < 0xdc00U && end - position >= 6U &&
      text[position] == '\\' && text[position + 1U] == 'u' &&
      unit(position + 2U, low) && low >= 0xdc00U && low < 0xe000U) {
    code = 0x10000U + ((code - 0xd800U) << 10U) + (low - 0xdc00U);
    position += 6U;
  }
  appendUtf8(code, out, written);
  return true;
}

// Reads a character; a byte outside of any valid sequence counts as one.
inline uint32_t decodeUtf8(const char *text, size_t size, size_t &at) {
  const uint8_t lead = static_cast<uint8_t>(text[at++]);
  const size_t extra =
      lead < 0xc2U || lead > 0xf4U ? 0U : 1U + (lead > 0xdfU) + (lead > 0xefU);
  uint32_t code = extra != 0 ? lead & (0x3fU >> extra) : lead;
  for (size_t i = 0; i < extra; i++) {
    if (at + i >= size || (text[at + i] & 0xc0) != 0x80)
      return lead;
    code = (code << 6U) | (text[at + i] & 0x3fU);
  }
  at += extra;
  return code;
}

// Regex search that backtracks over the pattern text itself.
struct Regex {
  const char *pattern = nullptr;
  size_t end = 0;
  const char *text = nullptr;
  size_t size = 0;
  bool plain = false; // The pattern is ordinary text.
  bool ignoreCase = false, multiline = false, dotAll = false, sticky = false;
  size_t captureCount = 1;
  uint32_t captures[32] = {}; // Begin and end of each; the match comes first.
  // Ways to go on after a mismatch, four words each: RegexStep and a count,
  // pattern position, text position, and the stack index of the open group.
  uint32_t *stack = nullptr;
  size_t used = 0, capacity = 0; // used > capacity: it was too small.
  uint32_t work = 0; // Remaining budget of small steps.

  char peek(size_t at) const { return at < end ? pattern[at] : '\0'; }
};

enum RegexStep : uint32_t {
  kGroupStep,  // Marks an open group and its round.
  kUndoStep,   // Restores a capture.
  kResumeStep, // Goes on, then `count` times more one character earlier.
  kAgainStep,  // Matches a lazy atom or group once more.
};

inline bool isWordCharacter(uint32_t c) {
  return c - '0' < 10U || (c | 32U) - 'a' < 26U || c == '_';
}

// Reads a character of the pattern, which may be escaped.
inline uint32_t regexCharacter(const Regex &r, size_t &at) {
  const char c = r.peek(at) == '\\' ? r.peek(++at) : '\0';
  static const char letters[] = "nrtvfb0", codes[] = "\n\r\t\v\f\b";
  if (const char *found = c != '\0' ? std::strchr(letters, c) : nullptr)
    return at++, static_cast<uint8_t>(codes[found - letters]);
  const int high = hexDigit(r.peek(at + 1U)), low = hexDigit(r.peek(at + 2U));
  if (c == 'x' && high >= 0 && low >= 0)
    return at += 3U, static_cast<uint32_t>(high * 16 + low);
  char utf8[4];
  size_t length = 0, next = at + 1U, first = 0;
  if (c == 'u' && decodeUnicodeEscape(r.pattern, next, r.end, utf8, length))
    return at = next, decodeUtf8(utf8, length, first);
  return at < r.end ? decodeUtf8(r.pattern, r.end, at) : 0;
}

// Whether `at` holds one of \d \w \s, or their opposites in capitals.
inline bool regexClass(const Regex &r, size_t at) {
  const char c = static_cast<char>(r.peek(at + 1U) | 32);
  return r.peek(at) == '\\' && (c == 'd' || c == 'w' || c == 's');
}

// Whether the set, class or character at `at` accepts c. Moves behind it, or
// past the end when a set is not closed.
inline bool regexAccepts(const Regex &r, size_t &at, uint32_t c) {
  const bool newline = c == '\n' || c == '\r' || c - 0x2028U < 2U;
  if (r.peek(at) == '.')
    return at++, r.dotAll || !newline;
  const bool set = r.peek(at) == '[';
  const bool inverted = set && r.peek(at + 1U) == '^';
  at += set + inverted;
  for (bool found = false;;) {
    if (set && (at >= r.end || r.pattern[at] == ']'))
      return at++, found != inverted;
    if (regexClass(r, at)) {
      const char kind = r.pattern[at + 1U];
      const bool in = (kind | 32) == 'w'   ? isWordCharacter(c)
                      : (kind | 32) == 'd' ? c - '0' < 10U
                                           : c == ' ' || c - '\t' < 5U ||
                                                 c == 0xa0U || c == 0xfeffU ||
                                                 newline;
      found |= in == (kind >= 'a');
      at += 2U;
    } else {
      const uint32_t first = regexCharacter(r, at);
      const bool range = set && r.peek(at) == '-' && r.peek(at + 1U) != ']' &&
                         !regexClass(r, at + 1U);
      const uint32_t last = range ? regexCharacter(r, ++at) : first;
      const uint32_t other =
          r.ignoreCase && (c | 32U) - 'a' < 26U ? c ^ 32U : c;
      found |= (c >= first && c <= last) || (other >= first && other <= last);
    }
    if (!set)
      return found;
  }
}

// Position of the `)`, or if asked the `|`, that ends what starts at `at`, or
// the end of the pattern; behind that when the pattern cannot be used. Counts
// the captures up to there, or up to a given position.
inline size_t regexSkip(const Regex &r, size_t at, bool branch = false,
                        size_t *captures = nullptr, size_t until = SIZE_MAX) {
  size_t depth = 0;
  for (; at < r.end && at < until; regexAccepts(r, at, 0)) {
    const char c = r.pattern[at], kind = r.peek(at + 2U);
    if (depth == 0 && (c == ')' || (branch && c == '|')))
      return at;
    depth += (c == '(') - (c == ')');
    if (c == '(' && r.peek(at + 1U) != '?')
      captures != nullptr && ++*captures;
    else if (c == '(' && kind != ':' && kind != '=' && kind != '!')
      return r.end + 1U;
  }
  return at + (depth != 0);
}

// Reads `*`, `+`, `?` or `{n,m}`, if any, and returns the position behind it.
inline size_t regexRepeat(const Regex &r, size_t at, uint32_t &min,
                          uint32_t &max, bool &lazy) {
  constexpr uint32_t kUnlimited = UINT32_MAX >> 2U;
  auto number = [&r, &at](uint32_t value) {
    for (uint32_t digits = 0; r.peek(at) >= '0' && r.peek(at) <= '9'; at++)
      value = digits = digits < 100000U ? digits * 10U + (r.peek(at) - '0')
                                        : digits;
    return value;
  };
  const char c = r.peek(at);
  const size_t begin = at++;
  min = c == '*' || c == '?' ? 0U : 1U;
  max = c == '*' || c == '+' ? kUnlimited : 1U;
  if (c == '{') {
    const uint32_t low = number(kUnlimited);
    const bool range = low != kUnlimited && r.peek(at) == ',';
    const uint32_t high = range ? number((at++, kUnlimited)) : low;
    if (low != kUnlimited && r.peek(at++) == '}')
      min = low, max = high;
    else
      at = begin; // An ordinary brace
  } else if (c != '*' && c != '+' && c != '?') {
    at = begin;
  }
  lazy = at != begin && r.peek(at) == '?';
  return at + lazy;
}

// Tries to match at captures[0].
inline bool regexMatch(Regex &r) {
  size_t at = 0, position = r.captures[0], next = 0;
  uint32_t group = UINT32_MAX, min = 0, max = 0;
  bool lazy = false;
  auto push = [&](uint32_t step, uint32_t count, size_t to, size_t from) {
    if ((r.used += 4U) > r.capacity)
      return;
    const uint32_t words[] = {step | (count << 2U), static_cast<uint32_t>(to),
                              static_cast<uint32_t>(from), group};
    std::memcpy(r.stack + r.used - 4U, words, sizeof(words));
  };
  auto accept = [&](size_t atom) {
    size_t behind = position;
    if (position >= r.size || r.work == 0 ||
        !regexAccepts(r, atom, decodeUtf8(r.text, r.size, behind)))
      return false;
    position = behind;
    r.work--;
    return true;
  };
  auto earlier = [&r](size_t from) {
    while (from > 0 && (r.text[--from] & 0xc0) == 0x80) {
    }
    return from;
  };
  auto word = [&r](size_t i) {
    return i < r.size && isWordCharacter(static_cast<uint8_t>(r.text[i]));
  };
  auto branch = [&] {
    const size_t other = regexSkip(r, at, true);
    if (r.peek(other) == '|')
      push(kResumeStep, 0, other + 1U, position);
  };
  // Starts another round of the group opened at `open`, or goes on after it.
  auto round = [&](size_t open, uint32_t rounds, bool again) {
    at = regexRepeat(r, regexSkip(r, open + 1U) + 1U, min, max, lazy);
    const bool choice = rounds >= min && rounds < max && !again;
    if (choice)
      push(lazy ? kAgainStep : kResumeStep, lazy ? rounds : 0U,
           lazy ? open : at, position);
    if (rounds >= max || (choice && lazy))
      return;
    push(kGroupStep, rounds + 1U, open, position);
    group = static_cast<uint32_t>(r.used - 4U);
    at = open + (r.peek(open + 1U) == '?' ? 3U : 1U);
    branch();
  };

  std::memset(r.captures + 2, 0xff, sizeof(r.captures) - 2U * sizeof(uint32_t));
  r.used = 0;
  for (branch(); r.used <= r.capacity && r.work > 0;) {
    r.work--;
    bool matched = true;
    const char c = at < r.end ? r.pattern[at] : ')', escaped = r.peek(at + 1U);
    if (c == ')' || c == '|') {
      if (group == UINT32_MAX) {
        r.captures[1] = static_cast<uint32_t>(position);
        return position >= r.captures[0];
      }
      const uint32_t rounds = r.stack[group] >> 2U, open = r.stack[group + 1U];
      const uint32_t from = r.stack[group + 2U];
      const char kind = r.peek(open + 1U) == '?' ? r.peek(open + 2U) : '(';
      regexRepeat(r, regexSkip(r, at) + 1U, min, max, lazy);
      matched = kind != '!' && (kind == '=' || position > from || rounds <= min);
      if (kind == '=' || kind == '!') {
        // Nothing in a lookahead is tried again, and for `!` neither is the
        // step before it, which goes on as if this had not matched.
        for (size_t i = kind == '!' ? group - 4U : group; i < r.used; i += 4U)
          r.stack[i] = (r.stack[i] & 3U) == kUndoStep ? kUndoStep : kGroupStep;
        position = from;
      }
      group = r.stack[group + 3U];
      if (matched && kind == '(') {
        size_t index = 1;
        regexSkip(r, 0, false, &index, open);
        uint32_t *capture = &r.captures[2U * index];
        push(kUndoStep, static_cast<uint32_t>(index), capture[0], capture[1]);
        capture[0] = from;
        capture[1] = static_cast<uint32_t>(position);
      }
      if (matched)
        round(open, rounds, false);
    } else if (c == '(') {
      if (escaped == '?' && r.peek(at + 2U) == '!')
        push(kResumeStep, 0, regexSkip(r, at + 1U) + 1U, position);
      round(at, 0, false);
    } else if (c == '^' || c == '$') {
      const size_t beside = c == '^' ? position - 1U : position; // May wrap
      matched = beside >= r.size || (r.multiline && r.text[beside] == '\n');
      at++;
    } else if (c == '\\' && (escaped | 32) == 'b') {
      matched = (word(position - 1U) != word(position)) == (escaped == 'b');
      at += 2U;
    } else if (c == '\\' && escaped >= '1' && escaped <= '9') {
      const uint32_t *capture = &r.captures[2U * (escaped - '0')];
      const size_t length = capture[1] - capture[0]; // 0 without a capture
      matched = length <= r.size - position && length <= r.work &&
                std::memcmp(r.text + position, r.text + (length ? *capture : 0U),
                            length) == 0;
      position += matched ? length : 0U;
      r.work -= matched ? static_cast<uint32_t>(length) : 0U;
      at += 2U;
    } else {
      regexAccepts(r, next = at, 0);
      next = regexRepeat(r, next, min, max, lazy);
      uint32_t count = 0;
      while (count < (lazy ? min : max) && accept(at))
        count++;
      matched = count >= min;
      if (matched && lazy && count < max)
        push(kAgainStep, max - count, at, position);
      else if (matched && count > min)
        push(kResumeStep, count - min - 1U, next, earlier(position));
      at = next;
    }

    while (!matched && r.used <= r.capacity) {
      if (r.used == 0)
        return false;
      const uint32_t *step = &r.stack[r.used -= 4U];
      const uint32_t kind = step[0] & 3U, count = step[0] >> 2U;
      if (kind == kUndoStep) {
        r.captures[2U * count] = step[1];
        r.captures[2U * count + 1U] = step[2];
      }
      if (kind == kGroupStep || kind == kUndoStep)
        continue;
      matched = true;
      at = step[1];
      position = step[2];
      group = step[3];
      if (kind == kResumeStep && count > 0) {
        push(kResumeStep, count - 1U, at, earlier(position));
      } else if (kind == kResumeStep) {
        if (at > 0 && r.pattern[at - 1U] == '|')
          branch();
      } else if (r.peek(at) == '(') {
        round(at, count, true);
      } else {
        matched = accept(at);
        if (matched && count > 1U)
          push(kAgainStep, count - 1U, at, position);
        regexAccepts(r, at, 0);
        at = regexRepeat(r, at, min, max, lazy);
      }
    }
  }
  return false;
}

// Finds the first match from captures[0] on, which moves along. Without one,
// the stack may have been too small or the work used up.
inline bool regexSearch(Regex &r) {
  for (size_t at = r.captures[0]; at <= r.size;) {
    r.captures[0] = static_cast<uint32_t>(at);
    r.captures[1] = static_cast<uint32_t>(at + r.end);
    if (r.plain ? r.end <= r.size - at &&
                      std::memcmp(r.text + at, r.pattern, r.end) == 0
                : regexMatch(r))
      return true;
    if (at == r.size || r.sticky || r.used > r.capacity ||
        (!r.plain && r.work == 0))
      break;
    r.plain ? at++ : decodeUtf8(r.text, r.size, at);
  }
  return false;
}

// Position behind the regex literal whose first `/` is before `at`, without
// its flags; 0 when the line does not hold one.
inline uint32_t regexEnd(const char *source, uint32_t at, uint32_t end) {
  for (bool set = false; at < end; at++) {
    const char c = source[at];
    if (c == '\n' || c == '\r')
      break;
    if (c == '/' && !set)
      return at + 1U;
    set = c == '[' || (set && c != ']');
    at += c == '\\';
  }
  return 0;
}

inline uint32_t toUint32(double value) {
  if (!std::isfinite(value) || value == 0.0) {
    return 0;
  }
  double wrapped = std::fmod(std::trunc(value), 4294967296.0);
  if (wrapped < 0) {
    wrapped += 4294967296.0;
  }
  return static_cast<uint32_t>(wrapped);
}

inline int32_t toInt32(double value) {
  const uint32_t wrapped = toUint32(value);
  return wrapped < UINT32_C(0x80000000)
             ? static_cast<int32_t>(wrapped)
             : static_cast<int32_t>(
                   -static_cast<int64_t>(UINT64_C(0x100000000) - wrapped));
}

enum class BlockKind : uint8_t {
  Free,
  String,
  Source,
  Object,
  Property,
  Array,
  Set,
  Values,
  Function,
  Promise,
  Date,
  Error,
  TypedArray,
  Map,
  Module,
  ExternalScratch,
  Cell,
  Accessor,
};

// Type of the values that a block stands for; Undefined for internal ones.
inline Tag tagOfBlock(BlockKind kind) {
  static constexpr Tag tags[] = {
      Tag::Undefined, Tag::String,    Tag::Undefined, Tag::Object,
      Tag::Undefined, Tag::Array,     Tag::Set,       Tag::Undefined,
      Tag::Function,  Tag::Promise,   Tag::Date,      Tag::Error,
      Tag::TypedArray, Tag::Map};
  const size_t index = static_cast<size_t>(kind);
  return index < sizeof(tags) ? tags[index] : Tag::Undefined;
}

// Whether values of the type refer to an object on the heap.
inline bool isObjectBlock(Tag tag) {
  return (tag >= Tag::Object && tag <= Tag::Function) || tag == Tag::Promise ||
         (tag >= Tag::Date && tag <= Tag::Map);
}

// Heap links and boxed object payloads are 32-bit offsets from heap_, not native
// pointers. This halves links on 64-bit tests and keeps PSRAM structures dense
// and relocatable on ESP32.

struct BlockHeader {
  uint32_t size = 0;
  BlockKind kind = BlockKind::Free;
  uint8_t marked = 0;
  // Source: imported module. String: stored somewhere, so appends must copy.
  // Function: stored somewhere, so a finished callback must stay.
  // Object: ObjectFlag bits. Property: 0 = plain, 1 = hidden from
  // enumeration, above = private member of the class one level less deep.
  uint16_t reserved = 0;
};

struct ObjectPayload {
  uint32_t firstProperty = 0;
  uint32_t parent = 0; // Prototype object. Map: its `extra` object.
};

enum ObjectFlag : uint16_t {
  kIsPrototype = 1,   // New properties may hide or reveal inherited ones.
  kNoPrototype = 2,   // Object.create(null)
  // Prototype or statics of a class: how many classes deep it inherits, from 1.
  // Private members carry it as well, which keeps `#x` of a class apart from
  // `#x` of its parent on the same object.
  kLevelShift = 2,
  kLevelMask = 63 << kLevelShift,
  kBuiltinShift = 8,  // Prototype of a built-in type: its BuiltinObject + 1.
  kProxy = 1 << 15,   // A ProxyPayload.
};

// A proxy is an object without properties. Every lookup on it ends where a
// missing property is handled, and only there its traps are looked for.
struct ProxyPayload : ObjectPayload {
  uint32_t target = 0;
  uint32_t handler = 0; // 0 once revoked.
};

struct PropertyPayload {
  uint32_t next = 0;
  // String block, in a Map any object; 0 once deleted. The entries of a weak
  // Map are hidden properties of its keys instead, with the Map as their key.
  uint32_t key = 0;
  Value value = {};
};

// Types other than plain objects keep fields and prototype in an `extra`
// object, which exists only once a script or subclass needs it.
struct CollectionPayload {
  uint32_t values = 0;
  uint32_t extra = 0;
};

struct ValuesPayload {
  uint32_t length = 0;
  uint32_t capacity = 0;
};

// The header holds the element type. The elements follow, unless kArrayView
// marks a TypedArrayView onto those of another block.
struct TypedArrayPayload {
  uint32_t length = 0;
  uint32_t extra = 0;
};

struct TypedArrayView : TypedArrayPayload {
  uint32_t owner = 0;
  uint32_t begin = 0; // In bytes
};
static constexpr uint16_t kArrayView = 256;
static constexpr uint16_t kWeakMap = 1;  // Map: its entries die with the keys.
static constexpr uint16_t kIterator = 1; // Array: has a next() method.
// Added to the Map constructor for `WeakMap` and `WeakSet`.
static constexpr uint32_t kWeakMapType = 256;
static constexpr uint32_t kWeakSetType = 512;

struct ParameterSpan {
  uint32_t start = 0;
  uint16_t length = 0;
  // ParameterFlag bits. Capture: constant. Function name: capture count.
  uint16_t reserved = 0;
};

enum ParameterFlag : uint16_t {
  kRestParameter = 1,
  kPlainParameter = 2, // Just a name, bound without running the parser.
};

enum FunctionFlag : uint16_t {
  kExpressionBody = 1,
  kAsyncFunction = 2,
  kArrowFunction = 4,
  kNoSelfName = 8, // The name is not visible as a variable of its own.
  kHoistingKnown = 16,
  kHoistingNeeded = 32,
  kMethod = 64,        // `home` is the object it was written in.
  kCapturesThis = 128, // Arrow function; the first captured value is `this`.
  kBoundFunction = 256, // Captured: the target, `this` and leading arguments.
  kClass = 512,
  kDerived = 1024,
  kHasFields = 2048,           // Its prototype has a ` fields` function.
  kImplicitConstructor = 4096, // The class has none written down.
  kFields = 8192,       // Runs the field initialisers of a class body.
  kStaticFields = 16384, // With kFields: the static ones.
  kHasSuper = kArrowFunction | kMethod | kClass,
};

// Followed by the parameters and then the captured variables.
struct FunctionPayload {
  uint32_t source = 0;
  uint32_t bodyStart = 0;
  uint32_t bodyEnd = 0;
  uint16_t flags = 0;
  uint8_t parameterCount = 0;
  uint8_t unused = 0;
  ParameterSpan name = {};
  uint32_t extra = 0; // Object with the function's own fields.
  uint32_t home = 0;  // Method: where `super` starts. Others: `prototype`.
};
static_assert(sizeof(FunctionPayload) == 32U);

// A variable of the enclosing function: its value, or the Cell that holds it.
struct Capture {
  Value value = {};
  ParameterSpan name = {};
};

struct CellPayload {
  Value value = {};
};

struct AccessorPayload {
  Value getter = {};
  Value setter = {};
};

enum PromiseJob : uint16_t {
  kHandlerJob,
  kFinallyJob,
  kNextTickJob,
  // Promise.all() and so on, in the order of their functions. The handlers are
  // the item's index and `child` is the combined promise, whose `result` holds
  // the values so far, followed by the number of items still open.
  kAllJob,
  kRaceJob,
  kAllSettledJob,
  kAnyJob,
};

struct PromisePayload {
  Value result = {};
  Value onFulfilled = {};
  Value onRejected = {};
  Value child = {};
  // Next in the job queue. While pending: the first of the reactions beyond
  // the one above, each a block of its own.
  uint32_t nextJob = 0;
  uint8_t state = 0; // 0 pending, 1 fulfilled, 2 rejected, 3 adopted.
  uint8_t queued = 0;
  uint16_t job = 0; // PromiseJob
  uint32_t extra = 0; // Object with the promise's own fields.
};

struct DatePayload {
  double milliseconds = 0;
};

enum class ErrorKind : uint8_t {
  Error,
  TypeError,
  RangeError,
  ReferenceError,
  SyntaxError,
  EvalError,
  UriError,
};

inline const char *errorKindName(ErrorKind kind) {
  switch (kind) {
  case ErrorKind::TypeError:
    return "TypeError";
  case ErrorKind::RangeError:
    return "RangeError";
  case ErrorKind::ReferenceError:
    return "ReferenceError";
  case ErrorKind::SyntaxError:
    return "SyntaxError";
  case ErrorKind::EvalError:
    return "EvalError";
  case ErrorKind::UriError:
    return "URIError";
  default:
    return "Error";
  }
}

struct ErrorPayload {
  // Fixed fields avoid allocating an object property chain for every error.
  Value name = {};
  Value message = {};
  uint32_t extra = 0;
  uint32_t reserved = 0;
};

struct ModulePayload {
  Value path = {};
  Value moduleObject = {};
  Value exportsAlias = {};
  Value failure = {};
  uint32_t source = 0;
  uint32_t next = 0;
  uint8_t state = 0; // 0 loading, 1 loaded, 2 failed.
  uint8_t reserved[3] = {};
};
static_assert(sizeof(ModulePayload) == 48U);

struct ScratchPayload {
  uint32_t next = 0;
  uint32_t dataOffset = 0;
};

struct Binding {
  const char *name = nullptr;
  Value value = {};
  uint32_t nameOwner = 0;
  uint16_t nameLength = 0;
  uint8_t constant = 0;
  uint8_t scopeDepth = 0;
};

struct NativeRecord {
  union {
    NativeFunction function;
    NativeMethodFunction method;
  } callback = {};
  void *userData = nullptr;
};

// Cached lexer output stays in the caller-owned workspace. The compact entry
// deliberately stores the token type as a byte so Runtime need not depend on
// the parser's Token declaration.
struct LexerCacheEntry {
  double number = 0;
  uint32_t source = 0;
  uint32_t position = 0;
  uint32_t end = 0;
  uint32_t nextPosition = 0;
  uint32_t tokenStart = 0;
  uint32_t tokenLength = 0;
  uint8_t tokenType = 0;
  uint8_t newlineBefore = 0;
  uint8_t reserved[6] = {};
};
static_assert(sizeof(LexerCacheEntry) == 40U);

// What is known about the block opened at begin.
struct SkipSpan {
  uint32_t source = 0; // Block offset; its low bits hold SkipFlag values.
  uint32_t begin = 0;
  uint32_t end = 0; // Closing brace, or 0 when unknown.
};

enum SkipFlag : uint32_t {
  kCapturesNothing = 1,
  kBlockHoistingKnown = 2,
  kBlockHoistingNeeded = 4,
  kSkipFlags = 7,
};

enum class BuiltinObject : uint8_t {
  Math,
  Json,
  Date,
  Array,
  Object,
  String,
  Number,
  Boolean,
  Promise,
  Error,
  TypeError,
  RangeError,
  ReferenceError,
  SyntaxError,
  EvalError,
  UriError,
  Map,
  Process,
  Set,
  Function,
  RegExp,
  Symbol,
  Proxy,
  Reflect,
  // Typed arrays, which share one prototype. An ArrayBuffer is one whose
  // elements cannot be reached.
  Uint8Array,
  Int8Array,
  Uint8ClampedArray,
  Int16Array,
  Uint16Array,
  Int32Array,
  Uint32Array,
  Float32Array,
  Float64Array,
  ArrayBuffer,
};
static constexpr size_t kBuiltinObjects =
    static_cast<size_t>(BuiltinObject::ArrayBuffer) + 1U;
static constexpr size_t kBuiltinPrototypes =
    static_cast<size_t>(BuiltinObject::Uint8Array) + 1U;

inline const char *builtinName(BuiltinObject type) {
  static const char *const names[] = {
      "Math",        "JSON",           "Date",
      "Array",       "Object",         "String",
      "Number",      "Boolean",        "Promise",
      "Error",       "TypeError",      "RangeError",
      "ReferenceError", "SyntaxError", "EvalError",
      "URIError",    "Map",            "process",
      "Set",         "Function",       "RegExp",
      "Symbol",      "Proxy",          "Reflect",
      "Uint8Array",
      "Int8Array",   "Uint8ClampedArray", "Int16Array",
      "Uint16Array", "Int32Array",     "Uint32Array",
      "Float32Array", "Float64Array",  "ArrayBuffer"};
  static_assert(sizeof(names) / sizeof(names[0]) == kBuiltinObjects);
  return names[static_cast<size_t>(type)];
}

// Built-in objects that are neither functions nor types.
inline bool isNamespace(BuiltinObject type) {
  return type == BuiltinObject::Math || type == BuiltinObject::Json ||
         type == BuiltinObject::Process || type == BuiltinObject::Reflect;
}

// Size of a typed array's elements as a power of two.
inline uint8_t elementShift(BuiltinObject type) {
  static constexpr uint8_t shifts[] = {0, 0, 0, 1, 1, 2, 2, 2, 3, 0};
  return shifts[static_cast<uint8_t>(type) -
                static_cast<uint8_t>(BuiltinObject::Uint8Array)];
}

// Functions listed together in builtinProperty() and builtinMethod() must stay
// in the order of their names there.
enum class BuiltinFunction : uint16_t {
  Require,
  SetConstructor,
  ParseInt,
  ParseFloat,
  IsNaN,
  IsFinite,
  SymbolFor,
  MathAbs,
  MathFloor,
  MathCeil,
  MathRound,
  MathMin,
  MathMax,
  MathPow,
  MathSqrt,
  MathTrunc,
  MathSin,
  MathCos,
  MathTan,
  MathLog,
  MathExp,
  MathAtan2,
  MathRandom,
  MathLog10,
  MathAsin,
  JsonParse,
  JsonStringify,
  DateCall,
  DateNow,
  DateParse,
  DateUtc,
  DateToIsoString,
  ArrayIsArray,
  ArrayFrom,
  ObjectKeys,
  ObjectValues,
  ObjectEntries,
  ObjectAssign,
  ObjectHasOwn,
  ObjectFromEntries,
  ObjectDefineProperty,
  ArrayPush,
  ArrayPop,
  ArrayShift,
  ArrayUnshift,
  ArraySlice,
  ArrayIndexOf,
  ArrayIncludes,
  ArrayJoin,
  ArrayConcat,
  ArrayForEach,
  ArrayMap,
  ArrayFilter,
  ArrayReduce,
  ArrayFind,
  ArraySome,
  ArrayEvery,
  ArrayReverse,
  ArraySort,
  ArraySplice,
  ArrayAt,
  ArrayEntries,
  ArrayKeys,
  ArrayValues,
  ArrayFindIndex,
  ArrayLastIndexOf,
  ArrayFill,
  ArrayFlat,
  ArrayFlatMap,
  ArrayNext,
  SetAdd,
  SetHas,
  SetDelete,
  SetClear,
  SetValues,
  SetForEach,
  SetEntries,
  StringCharAt,
  StringCharCodeAt,
  StringSlice,
  StringSubstring,
  StringSubstr,
  StringIncludes,
  StringIndexOf,
  StringStartsWith,
  StringEndsWith,
  StringTrim,
  StringUpper,
  StringLower,
  StringSplit,
  StringAt,
  StringReplace,
  StringReplaceAll,
  StringRepeat,
  StringPadStart,
  StringPadEnd,
  StringTrimStart,
  StringTrimEnd,
  StringLastIndexOf,
  StringConcat,
  StringLocaleCompare,
  StringMatch,
  StringMatchAll,
  StringSearch,
  RegExpTest,
  RegExpExec,
  NumberIsFinite,
  NumberIsNaN,
  NumberIsInteger,
  NumberToString,
  NumberToFixed,
  NumberValueOf,
  StringFromCharCode,
  StringRaw,
  PromiseResolve,
  PromiseReject,
  PromiseAll,
  PromiseRace,
  PromiseAllSettled,
  PromiseAny,
  PromiseThen,
  PromiseCatch,
  PromiseFinally,
  ErrorToString,
  DateGetTime,
  DateInstanceToIsoString,
  DateGetFullYear,
  DateGetMonth,
  DateGetDate,
  DateGetDay,
  DateGetHours,
  DateGetMinutes,
  DateGetSeconds,
  DateGetMilliseconds,
  TypedArrayFrom,
  TypedArrayOf,
  TypedArraySet,
  TypedArraySlice,
  TypedArraySubarray,
  TypedArrayFill,
  MapGet,
  MapSet,
  MapHas,
  MapDelete,
  MapClear,
  MapKeys,
  MapValues,
  MapEntries,
  MapForEach,
  MapAdd,
  ProcessCwd,
  ProcessNextTick,
  ObjectCreate,
  ObjectGetPrototypeOf,
  ObjectSetPrototypeOf,
  ObjectGetOwnPropertyNames,
  ObjectGetOwnPropertySymbols,
  ObjectDefineProperties,
  ObjectGetOwnPropertyDescriptor,
  ObjectIsExtensible,
  ObjectGetOwnPropertyDescriptors,
  ObjectFreeze,
  ObjectIs,
  ProxyRevocable,
  ProxyRevoke,
  ReflectGet,
  ReflectSet,
  ReflectHas,
  ReflectDeleteProperty,
  ReflectOwnKeys,
  ReflectApply,
  ReflectConstruct,
  ReflectDefineProperty,
  ObjectHasOwnProperty,
  ObjectIsPrototypeOf,
  ObjectPropertyIsEnumerable,
  ObjectToString,
  ObjectValueOf,
  FunctionCall,
  FunctionApply,
  FunctionBind,
  ValueToString,
};

static_assert(static_cast<uint16_t>(BuiltinFunction::ValueToString) <
              256U);

// Finds a name in a list separated by spaces, whose functions follow `first`.
inline Value findBuiltin(const char *names, BuiltinFunction first,
                         const char *key, size_t keyLength) {
  uint16_t function = static_cast<uint16_t>(first);
  for (const char *name = names;; name++, function++) {
    size_t at = 0;
    while (at < keyLength && name[at] == key[at] && name[at] > ' ')
      at++;
    if (at == keyLength && at > 0 && name[at] <= ' ')
      return boxed(Tag::BuiltinFunction, function);
    name += at;
    while (*name > ' ')
      name++;
    if (*name == '\0')
      break;
  }
  return boxed(Tag::Undefined);
}

} // namespace detail

class Parser;

/// Allocation-bounded JavaScript VM operating entirely in caller-owned memory.
class Runtime {
public:
  /// Move-disabled scope that owns temporary allocations until destruction.
  class ScratchLease {
  public:
    ScratchLease() = default;
    ScratchLease(const ScratchLease &) = delete;
    ScratchLease &operator=(const ScratchLease &) = delete;
    ScratchLease(ScratchLease &&) = delete;
    ScratchLease &operator=(ScratchLease &&) = delete;
    ~ScratchLease();

    /// Borrows aligned scratch memory, returning null when capacity is exhausted.
    void *allocate(size_t bytes,
                   size_t alignment = alignof(std::max_align_t));
    /// Returns an individual allocation before the lease itself ends.
    void release(void *memory);
    /// Reports bytes currently available through this lease's allocation policy.
    size_t available() const;
    /// Exposes this lease through callbacks accepted by C-style host APIs.
    ScratchAllocator allocator();
    /// Reports whether the runtime successfully created the lease.
    explicit operator bool() const { return runtime_ != nullptr; }

  private:
    friend class Runtime;
    explicit ScratchLease(Runtime *runtime) : runtime_(runtime) {}

    static void *allocateCallback(void *context, size_t bytes,
                                  size_t alignment);
    static void releaseCallback(void *context, void *memory);
    static size_t availableCallback(void *context);

    Runtime *runtime_ = nullptr;
    uint32_t firstBlock_ = 0;
  };

  /// Initializes a VM in the supplied aligned workspace using fixed capacities.
  Runtime(void *workspace, size_t workspaceBytes,
          const Options &options = Options{})
      : workspace_(static_cast<uint8_t *>(workspace)),
        workspaceBytes_(workspaceBytes), options_(options) {
    initializeWorkspace();
  }

  Runtime(const Runtime &) = delete;
  Runtime &operator=(const Runtime &) = delete;

  /// Reports whether the workspace could satisfy the configured metadata limits.
  bool ready() const { return ready_; }
  /// Returns the most recent bounded parse, runtime, or host error.
  const Error &error() const { return error_; }

  /// Constructs primitive values without allocating runtime heap storage.
  Value undefined() const { return detail::boxed(detail::Tag::Undefined); }
  /// Constructs JavaScript null.
  Value null() const { return detail::boxed(detail::Tag::Null); }
  /// Constructs a JavaScript boolean.
  Value boolean(bool value) const {
    return detail::boxed(detail::Tag::Boolean, value ? 1U : 0U);
  }
  /// Constructs a JavaScript number, canonicalizing NaN for value boxing.
  Value number(double value) const { return detail::number(value); }

  /// Inspects and converts values using JavaScript truthiness/number semantics.
  ValueType typeOf(Value value) const;
  /// Reports whether call() accepts the value as a function.
  bool isCallable(Value value) const;
  /// Applies JavaScript truthiness without allocating.
  bool isTruthy(Value value) const;
  /// Reports whether a value is JavaScript undefined.
  bool isUndefined(Value value) const {
    return detail::tagOf(value) == detail::Tag::Undefined;
  }
  /// Reports whether a value references a runtime string.
  bool isString(Value value) const {
    return detail::tagOf(value) == detail::Tag::String;
  }
  /// Reports whether a value is a number, including canonical NaN.
  bool isNumber(Value value) const {
    return !detail::isBoxed(value) ||
           detail::tagOf(value) == detail::Tag::NumberNaN;
  }
  /// Applies JavaScript numeric conversion, returning NaN on failure.
  double toNumber(Value value) const;
  /// Applies JavaScript boolean conversion.
  bool toBoolean(Value value) const { return isTruthy(value); }
  /// Returns a non-owning view of a runtime string, or an empty view.
  StringView stringView(Value value) const;
  /// Writes a bounded human-readable JavaScript representation.
  size_t format(Value value, char *out, size_t outSize) const;

  /// Allocates strings and collection values in the runtime workspace.
  Value makeString(const char *text, size_t length);
  /// Allocates a null-terminated host string in the runtime workspace.
  Value makeString(const char *text) {
    return makeString(text, text != nullptr ? std::strlen(text) : 0);
  }
  /// Allocates a string of exact length and returns its writable byte storage.
  Value makeStringBuffer(size_t length, char **data);
  /// Allocates an empty JavaScript object.
  Value makeObject();
  /// Allocates an array with optional reserved element capacity.
  Value makeArray(size_t reserve = 0);
  /// Allocates an empty JavaScript Set.
  Value makeSet();
  /// Allocates a byte-packed fixed-length Uint8Array.
  Value makeUint8Array(size_t length = 0);
  /// Allocates an empty string-keyed JavaScript Map.
  Value makeMap();
  /// Allocates a pending promise intended for later host settlement.
  Value makePromise();
  /// Rejects a promise using the current error and clears that host failure path.
  Value rejectCurrentError();
  /// Reads and mutates runtime-owned arrays and object properties.
  bool arrayPush(Value array, Value value);
  /// Returns an array's logical length, or zero for a non-array.
  size_t arrayLength(Value array) const;
  /// Returns an indexed element, or undefined when it is unavailable.
  Value arrayAt(Value array, size_t index) const;
  /// Replaces or extends an indexed array element.
  bool arraySet(Value array, size_t index, Value value);
  /// Sets an object property using a null-terminated key.
  bool objectSet(Value object, const char *key, Value value) {
    return objectSet(object, key, key != nullptr ? std::strlen(key) : 0, value);
  }
  /// Sets an object property using an explicit key byte length.
  bool objectSet(Value object, const char *key, size_t keyLength, Value value);
  /// Reads an object property using a null-terminated key.
  Value objectGet(Value object, const char *key) const {
    return objectGet(object, key, key != nullptr ? std::strlen(key) : 0);
  }
  /// Reads an object property using an explicit key byte length.
  Value objectGet(Value object, const char *key, size_t keyLength) const;
  /// Returns the number of own properties stored on an object.
  size_t objectPropertyCount(Value object) const;
  /// Steps through own properties in insertion order. Start with cursor 0;
  /// returns false after the last property.
  bool nextProperty(Value object, uint32_t &cursor, Value *key,
                    Value *value) const;

  /// Installs native callbacks or constant values at dotted global paths.
  bool bind(const char *path, NativeFunction function,
            void *userData = nullptr);
  /// Installs a receiver-aware native method at a dotted path.
  bool bindMethod(const char *path, NativeMethodFunction function,
                  void *userData = nullptr);
  /// Defines a host-provided global value, optionally preventing reassignment.
  bool set(const char *path, Value value, bool constant = true);
  /// Looks up a global binding, returning undefined when it is absent.
  Value get(const char *name) const;

  /// Evaluates source or invokes JavaScript functions within configured limits.
  RunResult eval(const char *source, size_t length);
  /// Evaluates null-terminated JavaScript source.
  RunResult eval(const char *source) {
    return eval(source, source != nullptr ? std::strlen(source) : 0);
  }
  /// Evaluates an entry module with CommonJS globals and import/export syntax.
  RunResult evalModule(const char *source, size_t length, const char *path);
  /// Calls a named global function with host-provided arguments.
  RunResult call(const char *name, const Value *args = nullptr,
                 size_t argc = 0);
  /// Calls a previously obtained callable value.
  RunResult call(Value function, const Value *args = nullptr, size_t argc = 0);
  /// Calls a named binding only when present and callable, reporting that choice.
  RunResult callIfFunction(const char *name, const Value *args, size_t argc,
                           bool *called);

  /// Reclaims unreachable workspace objects immediately.
  void collectGarbage();
  /// Keeps a value reachable across host calls until release(handle).
  RootHandle retain(Value value);
  /// Releases a host root; invalid or already released handles are harmless.
  void release(RootHandle handle);
  /// Reads a retained value, returning undefined for an invalid handle.
  Value retained(RootHandle handle) const;
  /// Inspects a promise and its settled result.
  PromiseState promiseState(Value promise) const;
  /// Returns a settled promise's value, or undefined while pending/invalid.
  Value promiseResult(Value promise) const;
  /// Resolves or rejects a pending host-created promise exactly once.
  bool settlePromise(Value promise, Value result, bool rejected = false);
  /// Passes a string to the configured JSON hook and wraps its result as a promise.
  Value parseJsonPromise(Value text);
  /// Runs at most maximum queued promise reactions.
  RunResult drainJobs(size_t maximum = 8);
  /// Reports whether promise handlers are ready to run. An awaitPending host
  /// returns true once this holds, so chained promises can make progress.
  bool hasPendingJobs();
  /// Returns workspace capacity, live heap use, peak use, and binding count.
  MemoryStats memoryStats() const;
  /// Borrows temporary workspace memory with automatic scope cleanup.
  ScratchLease leaseScratch();

  // Native functions use fail() to raise a normal script error.
  Value fail(const char *message) {
    if (message != nullptr) {
      setError(message, nullptr, 0);
    } else {
      setError(ErrorCode{219}, nullptr, 0);
    }
    return undefined();
  }
  Value fail(ErrorCode code) {
    setError(code, nullptr, 0);
    return undefined();
  }

private:
  friend class Parser;
  friend class JsonReader;

  struct NameRef {
    const char *data = nullptr;
    uint16_t length = 0;
    uint32_t owner = 0;
  };

  struct BindingCacheEntry {
    const char *name = nullptr;
    uint32_t owner = 0;
    uint16_t bindingCount = 0;
    uint16_t frameBase = 0;
    uint16_t length = 0;
    int16_t index = -1;
  };

  // Emptied by the collector, the only place that reuses these offsets. A
  // deleted property has no key and therefore never matches.
  struct PropertyCacheEntry {
    uint32_t object = 0;
    uint32_t property = 0;
  };

  static constexpr size_t kLookupCacheEntries = 4;
  static constexpr size_t kKeyCacheEntries = 32;
  static constexpr uint32_t kSmallBlockBytes = 64;

  uint8_t *workspace_ = nullptr;
  size_t workspaceBytes_ = 0;
  Options options_ = {};
  detail::Binding *bindings_ = nullptr;
  detail::NativeRecord *natives_ = nullptr;
  Value *temporaryRoots_ = nullptr;
  Value *hostRoots_ = nullptr;
  uint8_t *hostRootUsed_ = nullptr;
  uint32_t *gcWork_ = nullptr;
  detail::LexerCacheEntry *lexerCache_ = nullptr;
  detail::SkipSpan *skipSpans_ = nullptr;
  uint32_t *keyCache_ = nullptr; // Property names, shared between objects.
  // Objects that scripts reach as `Array.prototype` and so on, by
  // BuiltinObject. Zero until a script asks for one.
  uint32_t *prototypes_ = nullptr;
  uint8_t *heap_ = nullptr;
  uint32_t heapCapacity_ = 0;
  uint32_t heapUsed_ = 0;
  uint32_t peakHeapUsed_ = 0;
  uint32_t allocationDebt_ = 0;
  // Next-fit search positions for small and large blocks. Kept apart so a large
  // request does not step over the holes that small ones can still use.
  uint32_t allocationCursor_[2] = {8, 8};
  uint32_t recycled_ = 0; // One released block, reused before any search.
  uint32_t promiseJobHead_ = 0;
  uint32_t promiseJobTail_ = 0;
  uint32_t moduleHead_ = 0;
  uint32_t entrySource_ = 0;
  uint32_t activeSource_ = 0;
  uint32_t importedSourceBytes_ = 0;
  uint16_t bindingCount_ = 0;
  uint16_t globalBindingCount_ = 0;
  uint16_t nativeCount_ = 0;
  uint16_t temporaryRootCount_ = 0;
  uint16_t frameBase_ = 0;
  uint16_t scopeDepth_ = 0;
  uint16_t lexerCacheMask_ = 0;
  uint16_t skipSpanMask_ = 0;
  uint8_t callDepth_ = 0;
  uint8_t parseDepth_ = 0;
  uintptr_t stackBase_ = 0;
  uint8_t moduleCount_ = 0;
  uint32_t stepsRemaining_ = 0;
  uint32_t randomState_ = 0x91e10da5U;
  uint32_t symbolCount_ = 0;
  Value lastResult_ = {};
  uint32_t processEnv_ = 0;
  uint32_t processArgv_ = 0;
  uint32_t templates_ = 0; // Strings of tagged templates by heap position.
  Value thisValue_ = {};
  uint32_t activeFunction_ = 0;
  const Value *callArguments_ = nullptr;
  size_t callArgumentCount_ = 0;
  // A pending throw reuses error_ as the parser's existing unwind signal.
  Value exception_ = {};
  Error error_ = {};
  detail::ErrorKind failureKind_ = detail::ErrorKind::Error;
  bool exceptionPending_ = false;
  bool ready_ = false;
  bool running_ = false;
  uint8_t collectDepth_ = 0;
  bool hasFreeBlocks_ = false;
  bool hasAdoptedPromises_ = false;
  bool hasAccessors_ = false;
  mutable BindingCacheEntry bindingCache_[kLookupCacheEntries] = {};
  mutable PropertyCacheEntry propertyCache_[kLookupCacheEntries] = {};

  void initializeWorkspace();
  static uintptr_t stackAddress() {
    return reinterpret_cast<uintptr_t>(__builtin_frame_address(0));
  }
  // While a script runs, garbage is collected only between loop passes of the
  // outermost script code: its frame is the only one there, and it keeps no
  // values that are not rooted. collectDepth is the call depth of that code.
  void beginExecution(uint8_t collectDepth) {
    running_ = true;
    collectDepth_ = collectDepth;
    stackBase_ = stackAddress();
  }
  bool nativeStackExhausted() const {
    // Stacks grow downward on every supported target.
    return options_.maxNativeStackBytes != 0 &&
           static_cast<intptr_t>(stackBase_ - stackAddress()) >
               static_cast<intptr_t>(options_.maxNativeStackBytes);
  }
  static constexpr uint8_t kNeverCollect = UINT8_MAX;
  // Built-in and bound functions hold values of their own while they call.
  uint8_t collectDepthFor(Value function) {
    const detail::FunctionPayload *data = functionPayload(function);
    return data != nullptr && (data->flags & (detail::kBoundFunction |
                                              detail::kClass)) == 0
               ? 1U
               : kNeverCollect;
  }
  void collectInLoop() {
    if (callDepth_ != collectDepth_)
      return;
    // A heap without much room left must not be searched on every pass.
    const uint32_t pause = heapCapacity_ / 128U;
    if (allocationDebt_ >
        (pause < options_.maxGarbageBytes ? pause : options_.maxGarbageBytes))
      collectGarbageIfNeeded();
  }
  void clearError() {
    error_ = Error{};
    failureKind_ = detail::ErrorKind::Error;
    exception_ = undefined();
    exceptionPending_ = false;
  }
  void setError(const char *message, const char *source, size_t offset);
  void setError(ErrorCode code, const char *source, size_t offset);
  void setError(detail::ErrorKind kind, const char *message,
                const char *source, size_t offset);
  void setError(detail::ErrorKind kind, ErrorCode code, const char *source,
                size_t offset);
  void setErrorLocation(const char *source, size_t offset);
  Value makeError(detail::ErrorKind kind, Value message);
  Value takeFailure();
  Value raiseException(Value exception, const char *source = nullptr,
                       size_t offset = 0);
  const detail::ErrorPayload *errorPayload(Value error) const;
  bool step(const char *source, size_t offset);

  detail::BlockHeader *header(uint32_t offset) {
    return reinterpret_cast<detail::BlockHeader *>(heap_ + offset);
  }
  const detail::BlockHeader *header(uint32_t offset) const {
    return reinterpret_cast<const detail::BlockHeader *>(heap_ + offset);
  }
  void *payload(uint32_t offset) {
    return heap_ + offset + sizeof(detail::BlockHeader);
  }
  const void *payload(uint32_t offset) const {
    return heap_ + offset + sizeof(detail::BlockHeader);
  }
  bool validOffset(uint32_t offset, detail::BlockKind expected) const;
  uint32_t allocateBlock(detail::BlockKind kind, size_t payloadBytes,
                         bool reportOutOfMemory = true);
  uint32_t findFreeBlock(uint32_t from, uint32_t wanted);
  void releaseCallback(Value function);
  void releaseBlock(uint32_t offset);
  void collectGarbageIfNeeded() {
    // A nearly full heap lowers the threshold, so garbage never takes more than
    // a quarter of the free tail away from the next callback.
    const uint32_t headroom = (heapCapacity_ - heapUsed_) / 4U;
    if (allocationDebt_ > (options_.maxGarbageBytes < headroom
                               ? options_.maxGarbageBytes
                               : headroom))
      markAndSweep();
  }
  void markAndSweep();
  void clearSourceCaches() {
    templates_ = 0;
    if (lexerCache_ != nullptr) {
      const size_t count = static_cast<size_t>(lexerCacheMask_) + 1U;
      for (size_t i = 0; i < count; i++)
        lexerCache_[i] = detail::LexerCacheEntry{};
    }
    if (skipSpans_ != nullptr) {
      for (size_t i = 0; i <= skipSpanMask_; i++)
        skipSpans_[i] = detail::SkipSpan{};
    }
  }
  void *allocateScratch(ScratchLease &lease, size_t bytes, size_t alignment);
  void releaseScratch(ScratchLease &lease, void *memory);
  void releaseScratch(ScratchLease &lease);
  size_t scratchAvailable() const;
  void coalesceFreeBlocks();
  Value makeTextBlock(detail::BlockKind kind, detail::Tag tag,
                      const char *text, size_t length, char **data = nullptr);
  uint32_t sourceOffset(Value source) const;
  const char *sourceData(uint32_t sourceOffset) const;
  size_t sourceLength(uint32_t sourceOffset) const;
  bool isModuleSource(uint32_t sourceOffset) const;
  void setTextLength(Value value, size_t length);

  detail::CollectionPayload *collection(Value value);
  const detail::CollectionPayload *collection(Value value) const;
  detail::ValuesPayload *valuesPayload(uint32_t offset);
  const detail::ValuesPayload *valuesPayload(uint32_t offset) const;
  Value *valuesData(detail::ValuesPayload *values) const {
    return reinterpret_cast<Value *>(reinterpret_cast<uint8_t *>(values) +
                                     sizeof(*values));
  }
  const Value *valuesData(const detail::ValuesPayload *values) const {
    return reinterpret_cast<const Value *>(
        reinterpret_cast<const uint8_t *>(values) + sizeof(*values));
  }
  bool reserveCollection(Value collectionValue, size_t capacity);
  bool collectionPush(Value collectionValue, Value value, bool unique);
  bool collectionRemoveAt(Value collectionValue, size_t index, Value *removed);
  detail::TypedArrayPayload *typedArrayPayload(Value value) const;
  // Both expect a valid typed array.
  detail::BuiltinObject elementType(Value array) const {
    return static_cast<detail::BuiltinObject>(
        static_cast<uint8_t>(detail::BuiltinObject::Uint8Array) +
        (header(offsetOf(array))->reserved & (detail::kArrayView - 1U)));
  }
  uint8_t *typedArrayData(Value array) const;
  Value makeTypedArray(detail::BuiltinObject type, size_t length);
  Value makeArrayView(detail::BuiltinObject type, Value source, size_t begin,
                      size_t length);
  Value constructTypedArray(detail::BuiltinObject type, const Value *args,
                            size_t argc);
  bool lengthArgument(Value value, size_t *length);
  // Items of an array, Set, typed array or string; false for other values.
  bool sequenceLength(Value value, size_t *length) const;
  // Lists of keys(), values() and entries() are arrays that have next(), too.
  Value iterator(Value list) {
    if (detail::tagOf(list) == detail::Tag::Array)
      header(offsetOf(list))->reserved = detail::kIterator;
    return list;
  }
  // Whether iterating means reading by index: not once a script added fields
  // to such a list, as they may replace its next().
  bool isSequence(Value value, size_t *length) const {
    return sequenceLength(value, length) &&
           (detail::tagOf(value) != detail::Tag::Array ||
            header(offsetOf(value))->reserved != detail::kIterator ||
            fieldsOf(value) == 0);
  }
  bool openIterable(Value &value);
  bool nextItem(Value iterable, size_t index, uint32_t &cursor, Value *item);
  Value listOf(Value value);
  Value sequenceAt(Value value, size_t index);
  size_t typedArrayLength(Value value) const;
  Value typedArrayAt(Value value, size_t index) const;
  bool typedArraySet(Value value, size_t index, Value item);

  int findBinding(NameRef name) const;
  bool defineBinding(NameRef name, Value value, bool constant);
  bool defineVariable(NameRef name, const Value *value);
  int findInScope(NameRef name) const;
  bool pushBinding(NameRef name, Value value, uint8_t constant);
  bool assignBinding(size_t index, Value value);
  // The variable's value; Uninitialized before its declaration has run.
  Value bindingValue(size_t index) const {
    const Value value = bindings_[index].value;
    return detail::isInternal(value) ? cellValue(value) : value;
  }
  Value cellValue(Value value) const;
  void storeBinding(size_t index, Value value);
  Value makeCell(Value value);
  void renewCells(size_t firstBinding);
  Value builtinGlobal(NameRef name) const;
  detail::ModulePayload *moduleForSource(uint32_t source);
  const detail::ModulePayload *moduleForSource(uint32_t source) const;
  detail::ModulePayload *moduleForPath(const char *path, size_t length);
  Value moduleExports(const detail::ModulePayload &module) const;
  detail::ModulePayload *createModule(Value path, uint32_t source);
  Value executeModule(detail::ModulePayload &module);
  Value requireModule(Value request, uint32_t importerSource);
  bool setModuleExport(uint32_t source, const char *name, size_t length,
                       Value value);
  bool assignModuleExportsAlias(uint32_t source, Value value);
  void cacheModuleFailure(detail::ModulePayload &module);
  uint16_t enterScope();
  void leaveScope(uint16_t marker);

  // Own property of an object or entry of a Map, or 0. On a miss,
  // lastProperty receives the end of the list for appendProperty.
  uint32_t findProperty(Value object, const char *key, size_t keyLength,
                        uint32_t *lastProperty = nullptr) const;
  uint32_t findOwn(uint32_t object, const char *key, size_t keyLength,
                   uint32_t *lastProperty = nullptr) const;
  // Also searches the prototypes; chainEnd receives the last one on a miss.
  uint32_t findInherited(uint32_t object, const char *key, size_t keyLength,
                         uint32_t *chainEnd = nullptr) const;
  PropertyCacheEntry &propertySlot(uint32_t object, const char *key,
                                   size_t keyLength) const {
    const uint32_t ends =
        keyLength > 0
            ? (static_cast<uint32_t>(static_cast<uint8_t>(key[0])) << 8U) |
                  static_cast<uint8_t>(key[keyLength - 1U])
            : 0;
    return propertyCache_[((object >> 3U) ^ static_cast<uint32_t>(keyLength) ^
                           ends) &
                          (kLookupCacheEntries - 1U)];
  }
  void clearPropertyCache() const {
    for (PropertyCacheEntry &entry : propertyCache_)
      entry = PropertyCacheEntry{};
  }
  uint32_t appendProperty(uint32_t object, uint32_t lastProperty, uint32_t key,
                          Value value);
  detail::ObjectPayload *objectPayload(uint32_t offset) {
    return static_cast<detail::ObjectPayload *>(payload(offset));
  }
  const detail::ObjectPayload *objectPayload(uint32_t offset) const {
    return static_cast<const detail::ObjectPayload *>(payload(offset));
  }
  static uint32_t offsetOf(Value value) {
    return static_cast<uint32_t>(detail::payloadOf(value));
  }
  uint32_t *extraSlot(Value value) const;
  uint32_t fieldsOf(Value value) const;
  uint32_t requireFields(Value value);
  bool isObjectLike(Value value) const {
    return typeOf(value) > ValueType::String;
  }
  // Built-in type that provides a value's default methods.
  detail::BuiltinObject builtinType(Value value) const;
  detail::BuiltinObject builtinType(uint32_t object) const;
  uint32_t builtinPrototype(detail::BuiltinObject type);
  uint32_t functionPrototype(Value function);
  uint32_t prototypeOf(Value value);
  bool setPrototype(Value value, Value prototype);
  void linkPrototype(uint32_t object, uint32_t prototype);
  bool instanceOf(Value value, Value constructor);
  bool isErrorLike(Value value) const;
  // Whether an object's prototype chain ends at the one of a built-in type.
  bool inherits(Value value, detail::BuiltinObject type) const;
  Value makeRegex(Value pattern, const char *flags, size_t flagCount);
  bool prepareSearch(detail::Regex &regex, Value pattern, Value text);
  bool findMatch(detail::Regex &regex, size_t from);
  Value capture(const detail::Regex &regex, size_t index);
  Value matchDetails(const detail::Regex &regex, Value text);
  Value searchText(detail::BuiltinFunction function, Value text, Value pattern,
                   Value option);
  Value readProperty(uint32_t property, Value receiver);
  Value fieldProperty(uint32_t fields, Value receiver,
                      detail::BuiltinObject type, const char *key,
                      size_t keyLength);
  Value typeProperty(detail::BuiltinObject type, Value receiver,
                     const char *key, size_t keyLength);
  bool intrinsicProperty(Value receiver, const char *key, size_t keyLength,
                         Value *result);
  Value builtinMethod(detail::BuiltinObject type, const char *key,
                      size_t keyLength) const;
  bool writeProperty(uint32_t object, Value receiver, const char *key,
                     size_t keyLength, Value value);
  // The mark is stored in the property's header, see BlockHeader::reserved.
  uint32_t findMarked(uint32_t object, const char *key, size_t keyLength,
                      uint16_t mark, uint32_t *lastProperty) const;
  bool defineHidden(uint32_t object, const char *key, size_t keyLength,
                    Value value, uint16_t mark = 1);
  bool defineAccessor(uint32_t object, const char *key, size_t keyLength,
                      Value getter, Value setter, uint16_t mark);
  bool writeValue(uint32_t property, Value receiver, Value value);
  uint16_t privateMark(uint32_t home) const {
    return static_cast<uint16_t>(
        ((header(home)->reserved & detail::kLevelMask) >>
         detail::kLevelShift) +
        1U);
  }
  uint32_t findPrivate(Value receiver, NameRef name);
  Value getPrivate(Value receiver, NameRef name);
  bool setPrivate(Value receiver, NameRef name, Value value);
  bool linkClass(uint32_t prototype, Value parent, bool derived);
  void finishClass(Value function, uint32_t prototype, uint32_t statics,
                   Value parent, bool derived);
  Value constructParent(Value function, uint32_t object, const Value *args,
                        size_t argc);
  Value initialise(Value function, uint32_t object, const Value *args,
                   size_t argc);
  void runFields(Value function, Value object);
  Value superCall(const Value *args, size_t argc);
  bool defineProperty(Value target, Value key, Value descriptor);
  bool hasElement(Value value, StringView key, bool *numeric) const;
  bool hasOwn(Value value, StringView key) const;
  Value formatValue(Value value);
  Value constructValue(Value function, const Value *args, size_t argc);
  Value callBound(const detail::FunctionPayload &function, bool constructing,
                  const Value *args, size_t argc);
  Value applyValue(Value function, Value self, Value list);
  Value bindFunction(Value target, const Value *args, size_t argc);
  // Returns a string block holding the property name, or 0 when out of memory.
  uint32_t internKey(const char *key, size_t keyLength);
  // A symbol is a string that starts with a byte no UTF-8 text contains. A
  // number after it keeps symbols of the same name apart.
  static bool isSymbol(StringView text) {
    return text.size > 0 && text.data[0] == '\xFF';
  }
  // Map keys may be objects of any kind, everything else has a string.
  Value keyValue(const detail::PropertyPayload &property) const {
    return detail::boxed(detail::tagOfBlock(header(property.key)->kind),
                         property.key);
  }
  bool keyMatches(const detail::PropertyPayload &property, const char *key,
                  size_t keyLength) const {
    if (property.key == 0)
      return false;
    const auto *text = static_cast<const uint8_t *>(payload(property.key));
    uint32_t length = 0;
    std::memcpy(&length, text, sizeof(length));
    return length == keyLength &&
           header(property.key)->kind == detail::BlockKind::String &&
           std::memcmp(text + sizeof(length), key, keyLength) == 0;
  }
  detail::PropertyPayload *propertyPayload(uint32_t offset) {
    return static_cast<detail::PropertyPayload *>(payload(offset));
  }
  const detail::PropertyPayload *propertyPayload(uint32_t offset) const {
    return static_cast<const detail::PropertyPayload *>(payload(offset));
  }
  bool isProxy(Value value) const {
    return detail::tagOf(value) == detail::Tag::Object &&
           (header(offsetOf(value))->reserved & detail::kProxy) != 0;
  }
  const detail::ProxyPayload &proxyPayload(uint32_t proxy) const {
    return *static_cast<const detail::ProxyPayload *>(payload(proxy));
  }
  Value blockValue(uint32_t offset) const {
    return detail::boxed(detail::tagOfBlock(header(offset)->kind), offset);
  }
  // What a proxy, or several around each other, stand for. Other values stay.
  Value proxyTarget(Value value) const {
    while (isProxy(value))
      value = blockValue(proxyPayload(offsetOf(value)).target);
    return value;
  }
  bool trap(uint32_t proxy, const char *name, const Value *args, size_t argc,
            Value *result);
  Value proxyGet(uint32_t proxy, Value receiver, const char *key,
                 size_t keyLength);
  bool proxySet(uint32_t proxy, Value receiver, const char *key,
                size_t keyLength, Value value);
  // Reads and writes as traps and Reflect do: getters see another receiver.
  Value getFrom(Value object, Value key, Value receiver);
  bool setFrom(Value object, Value key, Value value, Value receiver);
  bool deleteFrom(Value object, Value key);
  Value ownKeys(Value object, bool names, bool symbols);
  enum class Own : uint8_t { None, Hidden, Enumerable };
  Own ownProperty(Value object, Value key);
  Value plain(Value value, bool values = true);
  Value callOnProxy(detail::BuiltinFunction function, Value proxy,
                    const Value *args, size_t argc);
  Value callBare(Value function, Value receiver, const Value *args,
                 size_t argc);
  Value getProperty(Value receiver, const char *key, size_t keyLength);
  bool setProperty(Value receiver, const char *key, size_t keyLength,
                   Value value);
  bool deleteProperty(Value object, const char *key, size_t keyLength);
  bool deleteIndex(Value receiver, NameRef name, int64_t index, bool numeric);
  bool hasIndex(Value receiver, Value key);
  bool copyObjectProperties(Value target, Value source);
  // Turns a computed key into an element index or a name.
  bool resolveIndex(Value receiver, Value key, NameRef *name, int64_t *index,
                    bool *numeric);
  Value readIndex(Value receiver, NameRef name, int64_t index, bool numeric);
  bool setIndex(Value receiver, NameRef name, int64_t index, bool numeric,
                Value value);
  bool isWeak(Value map) const {
    return header(offsetOf(map))->reserved == detail::kWeakMap;
  }
  bool mapSet(Value map, Value key, Value value);
  uint32_t findEntry(Value map, Value *key, uint32_t *lastProperty = nullptr);
  void unlinkProperty(uint32_t object, uint32_t property);
  bool nextKey(uint32_t object, uint32_t &cursor, Value *key) const;
  Value processEnvironment();
  Value processArguments();
  Value processCwd();

  Value makeFunction(uint32_t source, uint32_t bodyStart, uint32_t bodyEnd,
                     const detail::ParameterSpan *parameters,
                     size_t parameterCount, uint16_t flags,
                     detail::ParameterSpan name, size_t captureCount,
                     uint32_t home = 0);
  detail::FunctionPayload *functionPayload(Value function) {
    const uint32_t offset = static_cast<uint32_t>(detail::payloadOf(function));
    return detail::tagOf(function) == detail::Tag::Function &&
                   validOffset(offset, detail::BlockKind::Function)
               ? static_cast<detail::FunctionPayload *>(payload(offset))
               : nullptr;
  }
  static detail::ParameterSpan *
  functionParameters(detail::FunctionPayload *function) {
    return reinterpret_cast<detail::ParameterSpan *>(function + 1);
  }
  static detail::Capture *functionCaptures(detail::FunctionPayload *function) {
    return reinterpret_cast<detail::Capture *>(functionParameters(function) +
                                               function->parameterCount);
  }
  static const detail::Capture *
  functionCaptures(const detail::FunctionPayload *function) {
    return functionCaptures(const_cast<detail::FunctionPayload *>(function));
  }
  Value makeDate(double milliseconds);
  detail::PromisePayload *promisePayload(Value promise);
  const detail::PromisePayload *promisePayload(Value promise) const;
  Value awaitValue(Value value);
  void refreshAdoptedPromises();
  size_t runJobs(size_t maximum, bool outermost = false);
  bool queuePromiseReaction(Value promise);
  bool adoptPromise(Value promise, Value result, bool rejected);
  Value promiseThen(Value promise, Value onFulfilled, Value onRejected,
                    uint16_t job = detail::kHandlerJob);
  bool addReaction(Value source, Value onFulfilled, Value onRejected,
                   Value child, uint16_t job);
  Value combinePromises(Value items, uint16_t job);
  void settleCombined(Value combined, uint16_t job, size_t index, Value item,
                      bool rejected);
  Value callValue(Value function, Value receiver, const Value *args,
                  size_t argc, bool constructing = false);
  // Everything but script functions, kept out of their stack frames.
  Value callHost(Value function, Value receiver,
                 const Value *args, size_t argc);
  bool bindPattern(uint32_t source, const detail::ParameterSpan &parameter,
                   Value value, bool asyncBody);
  Value callBuiltin(detail::BuiltinFunction function, Value receiver,
                    const Value *args, size_t argc);
  Value builtinProperty(detail::BuiltinObject object, const char *key,
                        size_t keyLength);

  Value toStringValue(Value value);
  size_t formatDepth(Value value, char *out, size_t outSize,
                     uint8_t depth) const;
  bool strictEqual(Value left, Value right) const;
  int compare(Value left, Value right) const;
  Value concatenate(Value left, Value right);
  bool appendStringAssignment(Value left, Value right, Value *result);
  // Every place that stores a value passes it through share(). Only the target
  // of a string += then clears the mark, which makes later appends in place.
  // A function without the mark dies with the callback method it was passed to.
  Value share(Value value) {
    const detail::Tag tag = detail::tagOf(value);
    if (tag == detail::Tag::String || tag == detail::Tag::Function)
      header(static_cast<uint32_t>(detail::payloadOf(value)))->reserved = 1;
    return value;
  }
  void claimString(Value value) {
    if (detail::tagOf(value) == detail::Tag::String)
      header(static_cast<uint32_t>(detail::payloadOf(value)))->reserved = 0;
  }

  // Keeps in-place string appends from changing a value that the evaluator is
  // holding while other script code runs.
  class PinScope {
  public:
    explicit PinScope(Runtime &runtime)
        : runtime_(runtime), rootStart_(runtime.temporaryRootCount_) {}
    ~PinScope() { runtime_.temporaryRootCount_ = rootStart_; }
    PinScope(const PinScope &) = delete;
    PinScope &operator=(const PinScope &) = delete;

    void add(Value value) {
      if (detail::tagOf(value) != detail::Tag::String)
        return;
      if (runtime_.temporaryRootCount_ < runtime_.options_.maxTemporaryRoots) {
        runtime_.temporaryRoots_[runtime_.temporaryRootCount_++] = value;
      } else {
        // Root table full: force the next append to copy instead.
        runtime_.share(value);
      }
    }

    // Protects any value from the garbage collector, if there is room.
    bool keep(Value value) {
      if (runtime_.temporaryRootCount_ >= runtime_.options_.maxTemporaryRoots)
        return false;
      runtime_.temporaryRoots_[runtime_.temporaryRootCount_++] = value;
      return true;
    }

  private:
    Runtime &runtime_;
    uint16_t rootStart_;
  };
  bool pushRoot(Value value);
  void popRoots(uint16_t count);
  void markOffset(uint32_t offset, uint32_t &workCount, uint32_t &rescan);
  void markValue(Value value, uint32_t &workCount, uint32_t &rescan);

  Value jsonParse(StringView json);
  Value jsonStringify(Value value);
  // Object members with these values are left out; arrays show them as null.
  bool jsonOmits(Value value) const {
    return isUndefined(value) || typeOf(value) == ValueType::Function ||
           isSymbol(stringView(value));
  }
  size_t jsonMeasure(Value value, uint32_t *parents, size_t depth, bool &ok);
  char *jsonWrite(Value value, char *out, const char *end, uint32_t *parents,
                  size_t depth, bool &ok);

  int64_t nowMilliseconds() const;
  static int64_t daysFromCivil(int year, unsigned month, unsigned day);
  static void civilFromDays(int64_t days, int &year, unsigned &month,
                            unsigned &day);
  Value isoDate(double milliseconds);
};

inline Runtime::ScratchLease::~ScratchLease() {
  if (runtime_ != nullptr)
    runtime_->releaseScratch(*this);
}

inline void *Runtime::ScratchLease::allocate(size_t bytes, size_t alignment) {
  return runtime_ != nullptr
             ? runtime_->allocateScratch(*this, bytes, alignment)
             : nullptr;
}

inline void Runtime::ScratchLease::release(void *memory) {
  if (runtime_ != nullptr)
    runtime_->releaseScratch(*this, memory);
}

inline size_t Runtime::ScratchLease::available() const {
  return runtime_ != nullptr ? runtime_->scratchAvailable() : 0;
}

inline ScratchAllocator Runtime::ScratchLease::allocator() {
  return {this, allocateCallback, releaseCallback, availableCallback};
}

inline void *Runtime::ScratchLease::allocateCallback(void *context,
                                                     size_t bytes,
                                                     size_t alignment) {
  return context != nullptr
             ? static_cast<ScratchLease *>(context)->allocate(bytes, alignment)
             : nullptr;
}

inline void Runtime::ScratchLease::releaseCallback(void *context,
                                                   void *memory) {
  if (context != nullptr)
    static_cast<ScratchLease *>(context)->release(memory);
}

inline size_t Runtime::ScratchLease::availableCallback(void *context) {
  return context != nullptr
             ? static_cast<ScratchLease *>(context)->available()
             : 0;
}

inline void Runtime::initializeWorkspace() {
  if (workspace_ == nullptr || workspaceBytes_ < 1024 ||
      options_.maxBindings == 0 || options_.maxNatives == 0 ||
      options_.maxTemporaryRoots == 0 || options_.maxHostRoots == 0 ||
      options_.maxGcWork == 0 ||
      options_.maxCallArguments == 0 || options_.maxParseDepth == 0) {
    setError(ErrorCode{1}, nullptr, 0);
    return;
  }

  uintptr_t cursor = reinterpret_cast<uintptr_t>(workspace_);
  const uintptr_t end = cursor + workspaceBytes_;
  cursor = (cursor + 7U) & ~uintptr_t(7U);
  auto take = [&cursor, end](size_t bytes) -> void * {
    const size_t aligned = detail::align8(bytes);
    if (cursor > end || aligned > end - cursor) {
      return nullptr;
    }
    void *result = reinterpret_cast<void *>(cursor);
    cursor += aligned;
    return result;
  };

  bindings_ = static_cast<detail::Binding *>(
      take(sizeof(detail::Binding) * options_.maxBindings));
  natives_ = static_cast<detail::NativeRecord *>(
      take(sizeof(detail::NativeRecord) * options_.maxNatives));
  temporaryRoots_ = static_cast<Value *>(
      take(sizeof(Value) * options_.maxTemporaryRoots));
  hostRoots_ =
      static_cast<Value *>(take(sizeof(Value) * options_.maxHostRoots));
  hostRootUsed_ =
      static_cast<uint8_t *>(take(sizeof(uint8_t) * options_.maxHostRoots));
  gcWork_ = static_cast<uint32_t *>(
      take(sizeof(uint32_t) * options_.maxGcWork));
  auto powerOfTwo = [](uint16_t limit) {
    uint16_t count = limit > 0 ? 1 : 0;
    while (count != 0 && count <= limit / 2U)
      count = static_cast<uint16_t>(count * 2U);
    return count;
  };
  const uint16_t lexerCacheCount = powerOfTwo(options_.maxCachedTokens);
  if (lexerCacheCount > 0) {
    lexerCache_ = static_cast<detail::LexerCacheEntry *>(
        take(sizeof(detail::LexerCacheEntry) * lexerCacheCount));
    lexerCacheMask_ = static_cast<uint16_t>(lexerCacheCount - 1U);
  }
  const uint16_t skipSpanCount = powerOfTwo(options_.maxSkipSpans);
  if (skipSpanCount > 0) {
    skipSpans_ = static_cast<detail::SkipSpan *>(
        take(sizeof(detail::SkipSpan) * skipSpanCount));
    skipSpanMask_ = static_cast<uint16_t>(skipSpanCount - 1U);
  }
  keyCache_ =
      static_cast<uint32_t *>(take(sizeof(uint32_t) * kKeyCacheEntries));
  prototypes_ = static_cast<uint32_t *>(
      take(sizeof(uint32_t) * detail::kBuiltinPrototypes));
  if (bindings_ == nullptr || natives_ == nullptr || keyCache_ == nullptr ||
      prototypes_ == nullptr ||
      temporaryRoots_ == nullptr || hostRoots_ == nullptr ||
      hostRootUsed_ == nullptr || gcWork_ == nullptr ||
      (lexerCacheCount > 0 && lexerCache_ == nullptr) ||
      (skipSpanCount > 0 && skipSpans_ == nullptr) || cursor >= end ||
      end - cursor < 512 || end - cursor > UINT32_MAX) {
    bindings_ = nullptr;
    setError(ErrorCode{2}, nullptr, 0);
    return;
  }

  std::memset(workspace_, 0, workspaceBytes_);
  heap_ = reinterpret_cast<uint8_t *>(cursor);
  heapCapacity_ = static_cast<uint32_t>(end - cursor);
  heapUsed_ = 8; // Offset zero remains the null link in heap structures.
  peakHeapUsed_ = heapUsed_;
  lastResult_ = undefined();
  processEnv_ = 0;
  processArgv_ = 0;
  templates_ = 0;
  exception_ = undefined();
  thisValue_ = undefined();
  randomState_ ^= static_cast<uint32_t>(nowMilliseconds());
  ready_ = true;
}

inline void Runtime::setError(const char *message, const char *source,
                              size_t offset) {
  setError(detail::ErrorKind::Error, message, source, offset);
}

inline void Runtime::setError(detail::ErrorKind kind, const char *message,
                              const char *source, size_t offset) {
  if (error_.message[0] != '\0') {
    return;
  }
  if (message == nullptr) {
    setError(kind, ErrorCode{220}, source, offset);
    return;
  }
  failureKind_ = kind;
  std::snprintf(error_.message, sizeof(error_.message), "%s", message);
  setErrorLocation(source, offset);
}

inline void Runtime::setError(ErrorCode code, const char *source,
                              size_t offset) {
  setError(detail::ErrorKind::Error, code, source, offset);
}

inline void Runtime::setError(detail::ErrorKind kind, ErrorCode code,
                              const char *source, size_t offset) {
  if (error_.message[0] != '\0') {
    return;
  }
  failureKind_ = kind;
  formatErrorCode(code, error_.message);
  setErrorLocation(source, offset);
}

inline const detail::ErrorPayload *Runtime::errorPayload(Value error) const {
  const uint32_t offset = static_cast<uint32_t>(detail::payloadOf(error));
  return detail::tagOf(error) == detail::Tag::Error &&
                 validOffset(offset, detail::BlockKind::Error)
             ? static_cast<const detail::ErrorPayload *>(payload(offset))
             : nullptr;
}

inline Value Runtime::makeError(detail::ErrorKind kind, Value message) {
  Value text = isUndefined(message) ? makeString("") : toStringValue(message);
  if (error_.message[0] != '\0')
    return undefined();
  Value name = makeString(detail::errorKindName(kind));
  if (error_.message[0] != '\0')
    return undefined();
  const uint32_t offset = allocateBlock(detail::BlockKind::Error,
                                        sizeof(detail::ErrorPayload));
  if (offset == 0)
    return undefined();
  auto *data = static_cast<detail::ErrorPayload *>(payload(offset));
  data->name = share(name);
  data->message = share(text);
  return detail::boxed(detail::Tag::Error, offset);
}

inline Value Runtime::takeFailure() {
  if (error_.message[0] == '\0')
    return undefined();
  if (exceptionPending_) {
    const Value exception = exception_;
    clearError();
    return exception;
  }
  char message[sizeof(error_.message)];
  std::snprintf(message, sizeof(message), "%s", error_.message);
  const detail::ErrorKind kind = failureKind_;
  clearError();
  return makeError(kind, makeString(message));
}

inline Value Runtime::raiseException(Value exception, const char *source,
                                     size_t offset) {
  if (error_.message[0] != '\0')
    return undefined();
  exception_ = exception;
  exceptionPending_ = true;
  detail::ErrorKind kind = detail::ErrorKind::Error;
  if (isErrorLike(exception)) {
    const StringView name = stringView(objectGet(exception, "name"));
    for (uint8_t i = 0; i <= static_cast<uint8_t>(detail::ErrorKind::UriError);
         i++) {
      const auto candidate = static_cast<detail::ErrorKind>(i);
      const char *candidateName = detail::errorKindName(candidate);
      const size_t length = std::strlen(candidateName);
      if (name.size == length &&
          std::memcmp(name.data, candidateName, length) == 0) {
        kind = candidate;
        break;
      }
    }
  }
  char message[sizeof(error_.message)];
  if (format(exception, message, sizeof(message)) == 0)
    formatErrorCode(ErrorCode{225}, message);
  setError(kind, message, source, offset);
  return undefined();
}

inline void Runtime::setErrorLocation(const char *source, size_t offset) {
  if (source == nullptr) {
    return;
  }
  uint32_t line = 1;
  uint32_t column = 1;
  size_t at = 0;
  size_t lineStart = 0;
  for (; at < offset && source[at] != '\0'; at++) {
    if (source[at] == '\n') {
      line++;
      column = 1;
      lineStart = at + 1U;
    } else {
      column++;
    }
  }
  error_.line = line;
  error_.column = column;

  size_t copyStart = lineStart;
  if (at - copyStart >= sizeof(error_.sourceLine)) {
    copyStart = at - sizeof(error_.sourceLine) / 2U;
  }
  size_t lineEnd = at;
  while (source[lineEnd] != '\0' && source[lineEnd] != '\r' &&
         source[lineEnd] != '\n') {
    lineEnd++;
  }
  const size_t available = lineEnd - copyStart;
  const size_t amount = available < sizeof(error_.sourceLine) - 1U
                            ? available
                            : sizeof(error_.sourceLine) - 1U;
  if (amount > 0) {
    std::memcpy(error_.sourceLine, source + copyStart, amount);
  }
  error_.sourceLine[amount] = '\0';
  const size_t sourceColumn = at - copyStart;
  error_.sourceColumn = static_cast<uint16_t>(
      sourceColumn < amount ? sourceColumn : (amount > 0 ? amount - 1U : 0U));
}

inline bool Runtime::step(const char *source, size_t offset) {
  if (stepsRemaining_ == 0) {
    setError(ErrorCode{3}, source, offset);
    return false;
  }
  stepsRemaining_--;
  return true;
}

inline bool Runtime::validOffset(uint32_t offset,
                                 detail::BlockKind expected) const {
  return offset >= 8 && offset <= heapUsed_ &&
         sizeof(detail::BlockHeader) <= heapUsed_ - offset &&
         header(offset)->size >= sizeof(detail::BlockHeader) &&
         header(offset)->size <= heapUsed_ - offset &&
         header(offset)->kind == expected;
}

inline uint32_t Runtime::allocateBlock(detail::BlockKind kind,
                                      size_t payloadBytes,
                                      bool reportOutOfMemory) {
  constexpr size_t kAlignmentMask = 7U;
  if (!ready_ ||
      payloadBytes > UINT32_MAX - sizeof(detail::BlockHeader) -
                         kAlignmentMask) {
    if (reportOutOfMemory)
      setError(ErrorCode{4}, nullptr, 0);
    return 0;
  }
  const size_t wantedSize = detail::align8(
      sizeof(detail::BlockHeader) + payloadBytes);
  const uint32_t wanted = static_cast<uint32_t>(wantedSize);
  uint32_t &cursor = allocationCursor_[wanted > kSmallBlockBytes ? 1 : 0];
  const bool fitsTail = wanted <= heapCapacity_ - heapUsed_;
  uint32_t offset = 0;
  bool recycling = false;
  if (recycled_ != 0) {
    const detail::BlockHeader *block = header(recycled_);
    if (block->kind != detail::BlockKind::Free) {
      recycled_ = 0; // A search took it first.
    } else if (block->size >= wanted) {
      offset = recycled_;
      recycled_ = 0;
      recycling = true;
    }
  }
  if (offset == 0 && hasFreeBlocks_)
    offset = findFreeBlock(cursor, wanted);
  if (offset == 0 && !fitsTail && hasFreeBlocks_)
    offset = findFreeBlock(8, wanted); // Retry the holes behind the cursor.
  if (offset == 0 && !fitsTail) {
    if (reportOutOfMemory)
      setError(ErrorCode{4}, nullptr, 0);
    return 0;
  }

  if (offset != 0) {
    detail::BlockHeader *block = header(offset);
    const uint32_t remainder = block->size - wanted;
    if (remainder >= detail::align8(sizeof(detail::BlockHeader) + 8U)) {
      detail::BlockHeader *tail = header(offset + wanted);
      *tail = detail::BlockHeader{};
      tail->size = remainder;
      block->size = wanted;
      if (recycling)
        recycled_ = offset + wanted;
    }
    block->kind = kind;
    block->marked = 0;
    block->reserved = 0;
    if (!recycling)
      cursor = offset + block->size;
  } else {
    offset = heapUsed_;
    detail::BlockHeader *created = header(offset);
    *created = detail::BlockHeader{};
    created->size = wanted;
    created->kind = kind;
    heapUsed_ += wanted;
    if (heapUsed_ > peakHeapUsed_)
      peakHeapUsed_ = heapUsed_;
    cursor = heapUsed_;
  }
  std::memset(payload(offset), 0, wanted - sizeof(detail::BlockHeader));
  allocationDebt_ = allocationDebt_ > UINT32_MAX - wanted
                        ? UINT32_MAX
                        : allocationDebt_ + wanted;
  return offset;
}

// Frees a callback that nothing kept, so that `list.map(x => ...)` leaves no
// garbage behind. Blocks merge again at the next collection.
inline void Runtime::releaseCallback(Value function) {
  const uint32_t offset = static_cast<uint32_t>(detail::payloadOf(function));
  if (detail::tagOf(function) != detail::Tag::Function ||
      !validOffset(offset, detail::BlockKind::Function) ||
      header(offset)->reserved != 0)
    return;
  releaseBlock(offset);
}

inline void Runtime::releaseBlock(uint32_t offset) {
  detail::BlockHeader *block = header(offset);
  block->kind = detail::BlockKind::Free;
  allocationDebt_ -= allocationDebt_ < block->size ? allocationDebt_
                                                   : block->size;
  if (offset + block->size != heapUsed_) {
    recycled_ = offset;
    return;
  }
  heapUsed_ = offset;
  // Nothing may keep pointing past the end: blocks there get new boundaries.
  if (recycled_ >= heapUsed_)
    recycled_ = 0;
  for (uint32_t &cursor : allocationCursor_) {
    if (cursor > heapUsed_)
      cursor = heapUsed_;
  }
}

inline uint32_t Runtime::findFreeBlock(uint32_t from, uint32_t wanted) {
  for (uint32_t offset = from; offset < heapUsed_;) {
    const detail::BlockHeader *block = header(offset);
    if (block->size < sizeof(detail::BlockHeader) ||
        block->size > heapUsed_ - offset) {
      setError(ErrorCode{5}, nullptr, 0);
      return 0;
    }
    if (block->kind == detail::BlockKind::Free && block->size >= wanted)
      return offset;
    offset += block->size;
  }
  return 0;
}

inline Runtime::ScratchLease Runtime::leaseScratch() {
  if (!ready_)
    return ScratchLease();
  collectGarbage();
  return ScratchLease(this);
}

inline void *Runtime::allocateScratch(ScratchLease &lease, size_t bytes,
                                     size_t alignment) {
  if (bytes == 0 || alignment == 0 || (alignment & (alignment - 1U)) != 0)
    return nullptr;
  if (alignment < alignof(void *))
    alignment = alignof(void *);
  if (bytes > UINT32_MAX - sizeof(detail::ScratchPayload) ||
      alignment - 1U > UINT32_MAX - sizeof(detail::ScratchPayload) - bytes) {
    return nullptr;
  }
  const size_t payloadBytes =
      sizeof(detail::ScratchPayload) + alignment - 1U + bytes;
  const uint32_t offset = allocateBlock(detail::BlockKind::ExternalScratch,
                                        payloadBytes, false);
  if (offset == 0)
    return nullptr;
  auto *scratch = static_cast<detail::ScratchPayload *>(payload(offset));
  const uintptr_t begin = reinterpret_cast<uintptr_t>(scratch + 1);
  const uintptr_t aligned = (begin + alignment - 1U) & ~(alignment - 1U);
  const uintptr_t blockEnd =
      reinterpret_cast<uintptr_t>(header(offset)) + header(offset)->size;
  if (aligned > blockEnd || bytes > blockEnd - aligned) {
    header(offset)->kind = detail::BlockKind::Free;
    coalesceFreeBlocks();
    return nullptr;
  }
  scratch->next = lease.firstBlock_;
  scratch->dataOffset =
      static_cast<uint32_t>(aligned - reinterpret_cast<uintptr_t>(header(offset)));
  lease.firstBlock_ = offset;
  return reinterpret_cast<void *>(aligned);
}

inline void Runtime::releaseScratch(ScratchLease &lease, void *memory) {
  if (memory == nullptr)
    return;
  uint32_t *link = &lease.firstBlock_;
  while (*link != 0) {
    const uint32_t offset = *link;
    if (!validOffset(offset, detail::BlockKind::ExternalScratch))
      return;
    auto *scratch = static_cast<detail::ScratchPayload *>(payload(offset));
    if (reinterpret_cast<uintptr_t>(header(offset)) + scratch->dataOffset ==
        reinterpret_cast<uintptr_t>(memory)) {
      *link = scratch->next;
      header(offset)->kind = detail::BlockKind::Free;
      coalesceFreeBlocks();
      return;
    }
    link = &scratch->next;
  }
}

inline void Runtime::releaseScratch(ScratchLease &lease) {
  uint32_t offset = lease.firstBlock_;
  lease.firstBlock_ = 0;
  while (offset != 0) {
    if (!validOffset(offset, detail::BlockKind::ExternalScratch))
      return;
    auto *scratch = static_cast<detail::ScratchPayload *>(payload(offset));
    const uint32_t next = scratch->next;
    header(offset)->kind = detail::BlockKind::Free;
    offset = next;
  }
  coalesceFreeBlocks();
}

inline size_t Runtime::scratchAvailable() const {
  size_t bytes = heapCapacity_ > heapUsed_ ? heapCapacity_ - heapUsed_ : 0;
  for (uint32_t offset = 8; offset < heapUsed_;
       offset += header(offset)->size) {
    if (header(offset)->kind == detail::BlockKind::Free)
      bytes += header(offset)->size;
  }
  return bytes;
}

inline void Runtime::coalesceFreeBlocks() {
  hasFreeBlocks_ = false;
  recycled_ = 0;
  allocationCursor_[0] = allocationCursor_[1] = 8;
  uint32_t offset = 8;
  while (offset < heapUsed_) {
    detail::BlockHeader *block = header(offset);
    if (block->size < sizeof(detail::BlockHeader) ||
        block->size > heapUsed_ - offset) {
      setError(ErrorCode{5}, nullptr, 0);
      return;
    }
    if (block->kind == detail::BlockKind::Free) {
      while (offset + block->size < heapUsed_) {
        const uint32_t nextOffset = offset + block->size;
        detail::BlockHeader *next = header(nextOffset);
        if (next->size < sizeof(detail::BlockHeader) ||
            next->size > heapUsed_ - nextOffset) {
          setError(ErrorCode{5}, nullptr, 0);
          return;
        }
        if (next->kind != detail::BlockKind::Free)
          break;
        block->size += next->size;
      }
      if (offset + block->size == heapUsed_) {
        heapUsed_ = offset;
        return;
      }
      hasFreeBlocks_ = true;
    }
    offset += block->size;
  }
}

inline Value Runtime::makeTextBlock(detail::BlockKind kind, detail::Tag tag,
                                    const char *text, size_t length,
                                    char **data) {
  if (length > UINT32_MAX - sizeof(uint32_t) - 1U) {
    return fail(ErrorCode{6});
  }
  const uint32_t offset =
      allocateBlock(kind, sizeof(uint32_t) + length + 1U);
  if (offset == 0) {
    return undefined();
  }
  uint8_t *blockData = static_cast<uint8_t *>(payload(offset));
  const uint32_t storedLength = static_cast<uint32_t>(length);
  std::memcpy(blockData, &storedLength, sizeof(storedLength));
  char *characters = reinterpret_cast<char *>(blockData + sizeof(uint32_t));
  if (text != nullptr && length > 0) {
    std::memcpy(characters, text, length);
  }
  characters[length] = '\0';
  if (data != nullptr) {
    *data = characters;
  }
  return detail::boxed(tag, offset);
}

inline Value Runtime::makeString(const char *text, size_t length) {
  return makeTextBlock(detail::BlockKind::String, detail::Tag::String, text,
                       length);
}

inline Value Runtime::makeStringBuffer(size_t length, char **data) {
  if (data != nullptr) {
    *data = nullptr;
  }
  return makeTextBlock(detail::BlockKind::String, detail::Tag::String, nullptr,
                       length, data);
}

inline void Runtime::setTextLength(Value value, size_t length) {
  const uint32_t offset = static_cast<uint32_t>(detail::payloadOf(value));
  const detail::Tag tag = detail::tagOf(value);
  const detail::BlockKind kind =
      tag == detail::Tag::String ? detail::BlockKind::String
                                 : detail::BlockKind::Source;
  if (!validOffset(offset, kind) || length > UINT32_MAX) {
    return;
  }
  uint8_t *blockData = static_cast<uint8_t *>(payload(offset));
  uint32_t capacity = header(offset)->size - sizeof(detail::BlockHeader) -
                      sizeof(uint32_t) - 1U;
  if (length > capacity) {
    return;
  }
  const uint32_t stored = static_cast<uint32_t>(length);
  std::memcpy(blockData, &stored, sizeof(stored));
  reinterpret_cast<char *>(blockData + sizeof(uint32_t))[length] = '\0';
}

inline uint32_t Runtime::sourceOffset(Value source) const {
  return detail::tagOf(source) == detail::Tag::Source
             ? static_cast<uint32_t>(detail::payloadOf(source))
             : 0;
}

inline const char *Runtime::sourceData(uint32_t offset) const {
  if (!validOffset(offset, detail::BlockKind::Source)) {
    return nullptr;
  }
  return reinterpret_cast<const char *>(payload(offset)) + sizeof(uint32_t);
}

inline size_t Runtime::sourceLength(uint32_t offset) const {
  if (!validOffset(offset, detail::BlockKind::Source)) {
    return 0;
  }
  uint32_t length = 0;
  std::memcpy(&length, payload(offset), sizeof(length));
  return length;
}

inline bool Runtime::isModuleSource(uint32_t offset) const {
  return validOffset(offset, detail::BlockKind::Source) &&
         header(offset)->reserved != 0;
}

inline StringView Runtime::stringView(Value value) const {
  if (detail::tagOf(value) != detail::Tag::String) {
    return {};
  }
  const uint32_t offset = static_cast<uint32_t>(detail::payloadOf(value));
  if (!validOffset(offset, detail::BlockKind::String)) {
    return {};
  }
  uint32_t length = 0;
  std::memcpy(&length, payload(offset), sizeof(length));
  return {reinterpret_cast<const char *>(payload(offset)) + sizeof(uint32_t),
          length};
}

inline ValueType Runtime::typeOf(Value value) const {
  if (!detail::isBoxed(value) ||
      detail::tagOf(value) == detail::Tag::NumberNaN) {
    return ValueType::Number;
  }
  switch (detail::tagOf(value)) {
  case detail::Tag::Undefined:
    return ValueType::Undefined;
  case detail::Tag::Null:
    return ValueType::Null;
  case detail::Tag::Boolean:
    return ValueType::Boolean;
  case detail::Tag::String:
    return ValueType::String;
  case detail::Tag::Object:
  case detail::Tag::Date:
  case detail::Tag::Error:
  case detail::Tag::TypedArray:
  case detail::Tag::Map:
    return ValueType::Object;
  case detail::Tag::Promise:
    return ValueType::Promise;
  case detail::Tag::BuiltinObject: {
    return detail::isNamespace(
               static_cast<detail::BuiltinObject>(detail::payloadOf(value)))
               ? ValueType::Object
               : ValueType::Function;
  }
  case detail::Tag::Array:
    return ValueType::Array;
  case detail::Tag::Set:
    return ValueType::Set;
  case detail::Tag::Function:
  case detail::Tag::Native:
  case detail::Tag::NativeMethod:
  case detail::Tag::Resolver:
  case detail::Tag::BuiltinFunction:
    return ValueType::Function;
  default:
    return ValueType::Undefined;
  }
}

inline bool Runtime::isCallable(Value value) const {
  const detail::Tag tag = detail::tagOf(value);
  return tag == detail::Tag::Function || tag == detail::Tag::Native ||
         tag == detail::Tag::NativeMethod || tag == detail::Tag::Resolver ||
         tag == detail::Tag::BuiltinFunction ||
         (tag == detail::Tag::BuiltinObject &&
          !detail::isNamespace(
              static_cast<detail::BuiltinObject>(detail::payloadOf(value)))) ||
         (isProxy(value) &&
          detail::tagOf(proxyTarget(value)) == detail::Tag::Function);
}

inline bool Runtime::isTruthy(Value value) const {
  switch (typeOf(value)) {
  case ValueType::Undefined:
  case ValueType::Null:
    return false;
  case ValueType::Boolean:
    return detail::payloadOf(value) != 0;
  case ValueType::Number: {
    const double numeric = detail::numberOf(value);
    return numeric != 0.0 && !std::isnan(numeric);
  }
  case ValueType::String:
    return stringView(value).size != 0;
  default:
    return true;
  }
}

inline double Runtime::toNumber(Value value) const {
  switch (typeOf(value)) {
  case ValueType::Number:
    return detail::numberOf(value);
  case ValueType::Boolean:
    return detail::payloadOf(value) != 0 ? 1.0 : 0.0;
  case ValueType::Null:
    return 0.0;
  case ValueType::String: {
    const StringView text = stringView(value);
    if (text.data == nullptr || text.size == 0) {
      return 0.0;
    }
    char *end = nullptr;
    const double parsed = std::strtod(text.data, &end);
    return end == text.data ? std::numeric_limits<double>::quiet_NaN() : parsed;
  }
  case ValueType::Object: {
    const uint32_t offset = static_cast<uint32_t>(detail::payloadOf(value));
    if (detail::tagOf(value) == detail::Tag::Date &&
        validOffset(offset, detail::BlockKind::Date)) {
      return static_cast<const detail::DatePayload *>(payload(offset))
          ->milliseconds;
    }
    return std::numeric_limits<double>::quiet_NaN();
  }
  default:
    return std::numeric_limits<double>::quiet_NaN();
  }
}

inline size_t Runtime::format(Value value, char *out, size_t outSize) const {
  return formatDepth(value, out, outSize, 0);
}

inline size_t Runtime::formatDepth(Value value, char *out, size_t outSize,
                                  uint8_t depth) const {
  const detail::Tag tag = detail::tagOf(value);
  if (depth > 0 && (tag == detail::Tag::Undefined || tag == detail::Tag::Null))
    return 0; // Array elements without a value
  size_t written = 0;
  auto append = [&out, outSize, &written](const char *text, size_t length) {
    if (out != nullptr && outSize > 0 && written < outSize - 1U) {
      const size_t room = outSize - 1U - written;
      const size_t amount = length < room ? length : room;
      std::memcpy(out + written, text, amount);
    }
    written += length;
  };

  char numberText[40];
  switch (typeOf(value)) {
  case ValueType::Undefined:
    append("undefined", 9);
    break;
  case ValueType::Null:
    append("null", 4);
    break;
  case ValueType::Boolean:
    if (detail::payloadOf(value) != 0) {
      append("true", 4);
    } else {
      append("false", 5);
    }
    break;
  case ValueType::Number: {
    const double numeric = detail::numberOf(value);
    if (std::isnan(numeric)) {
      append("NaN", 3);
    } else if (std::isinf(numeric)) {
      append(numeric < 0 ? "-Infinity" : "Infinity", numeric < 0 ? 9 : 8);
    } else {
      // Integers print in full below 1e21, as in JavaScript.
      const double magnitude = std::fabs(numeric);
      const int length = std::snprintf(
          numberText, sizeof(numberText),
          magnitude >= 1e15 && magnitude < 1e21 ? "%.0f" : "%.15g", numeric);
      if (length > 0) {
        append(numberText, static_cast<size_t>(length));
      }
    }
    break;
  }
  case ValueType::String: {
    const StringView text = stringView(value);
    append(text.data != nullptr ? text.data : "", text.size);
    break;
  }
  case ValueType::Array: {
    if (depth >= 12) {
      append("[...]", 5);
      break;
    }
    const size_t length = arrayLength(value);
    for (size_t i = 0; i < length; i++) {
      if (i != 0) {
        append(",", 1);
      }
      char *elementOut =
          out != nullptr && written < outSize ? out + written : nullptr;
      const size_t elementRoom =
          out != nullptr && written < outSize ? outSize - written : 0;
      written +=
          formatDepth(arrayAt(value, i), elementOut, elementRoom, depth + 1U);
    }
    break;
  }
  case ValueType::Set:
    append("[object Set]", 12);
    break;
  case ValueType::Promise:
    append("[object Promise]", 16);
    break;
  case ValueType::Object:
    if (detail::tagOf(value) == detail::Tag::Date) {
      append("[object Date]", 13);
    } else if (detail::tagOf(value) == detail::Tag::TypedArray) {
      if (elementType(value) == detail::BuiltinObject::ArrayBuffer)
        append("[object ArrayBuffer]", 20);
      for (size_t i = 0; i < typedArrayLength(value); i++) {
        if (i != 0)
          append(",", 1);
        append(numberText, formatDepth(typedArrayAt(value, i), numberText,
                                       sizeof(numberText), depth + 1U));
      }
    } else if (detail::tagOf(value) == detail::Tag::Map) {
      append("[object Map]", 12);
    } else if (isErrorLike(value)) {
      const StringView name = stringView(objectGet(value, "name"));
      const StringView message = stringView(objectGet(value, "message"));
      append(name.data != nullptr ? name.data : "Error",
             name.data != nullptr ? name.size : 5U);
      if (message.size > 0) {
        append(": ", 2);
        append(message.data, message.size);
      }
    } else {
      append("[object Object]", 15);
    }
    break;
  case ValueType::Function:
    append("[function]", 10);
    break;
  }
  if (out != nullptr && outSize > 0) {
    out[written < outSize ? written : outSize - 1U] = '\0';
  }
  return written;
}

inline Value Runtime::toStringValue(Value value) {
  if (isString(value)) {
    return value;
  }
  // Objects may bring their own toString().
  const uint32_t fields = running_ ? fieldsOf(value) : 0;
  const uint32_t found =
      fields != 0 ? findInherited(fields, "toString", 8) : 0;
  if (found != 0 || (fields != 0 && isProxy(value))) {
    const Value method = getProperty(value, "toString", 8);
    const Value text = isCallable(method)
                           ? callValue(method, value, nullptr, 0)
                           : undefined();
    if (error_.message[0] != '\0')
      return undefined();
    if (!isObjectLike(text))
      return formatValue(text);
  }
  return formatValue(value);
}

// The built-in text form, which never calls back into a script.
inline Value Runtime::formatValue(Value value) {
  if (isString(value))
    return value;
  const size_t length = format(value, nullptr, 0);
  char *buffer = nullptr;
  Value result = makeStringBuffer(length, &buffer);
  if (buffer != nullptr) {
    format(value, buffer, length + 1U);
  }
  return result;
}

inline Value Runtime::makeObject() {
  const uint32_t offset = allocateBlock(detail::BlockKind::Object,
                                        sizeof(detail::ObjectPayload));
  if (offset == 0)
    return undefined();
  return detail::boxed(detail::Tag::Object, offset);
}

inline Value Runtime::makeArray(size_t reserve) {
  const uint32_t offset = allocateBlock(detail::BlockKind::Array,
                                        sizeof(detail::CollectionPayload));
  if (offset == 0) {
    return undefined();
  }
  Value array = detail::boxed(detail::Tag::Array, offset);
  if (!reserveCollection(array, reserve)) {
    return undefined();
  }
  return array;
}

inline Value Runtime::makeSet() {
  const uint32_t offset = allocateBlock(detail::BlockKind::Set,
                                        sizeof(detail::CollectionPayload));
  if (offset == 0) {
    return undefined();
  }
  Value set = detail::boxed(detail::Tag::Set, offset);
  if (!reserveCollection(set, 4)) {
    return undefined();
  }
  return set;
}

inline Value Runtime::makeUint8Array(size_t length) {
  return makeTypedArray(detail::BuiltinObject::Uint8Array, length);
}

inline Value Runtime::makeTypedArray(detail::BuiltinObject type,
                                     size_t length) {
  const uint8_t shift = detail::elementShift(type);
  if (length > (UINT32_MAX - 64U) >> shift)
    return fail(ErrorCode{89});
  const uint32_t offset =
      allocateBlock(detail::BlockKind::TypedArray,
                    sizeof(detail::TypedArrayPayload) + (length << shift));
  if (offset == 0)
    return undefined();
  header(offset)->reserved = static_cast<uint16_t>(
      static_cast<uint8_t>(type) -
      static_cast<uint8_t>(detail::BuiltinObject::Uint8Array));
  static_cast<detail::TypedArrayPayload *>(payload(offset))->length =
      static_cast<uint32_t>(length);
  return detail::boxed(detail::Tag::TypedArray, offset);
}

// Shares the elements of source from the given byte on.
inline Value Runtime::makeArrayView(detail::BuiltinObject type, Value source,
                                    size_t begin, size_t length) {
  uint32_t owner = offsetOf(source);
  if ((header(owner)->reserved & detail::kArrayView) != 0) {
    const auto *view =
        static_cast<const detail::TypedArrayView *>(payload(owner));
    owner = view->owner;
    begin += view->begin;
  }
  const Value array = makeTypedArray(
      type, (sizeof(detail::TypedArrayView) -
             sizeof(detail::TypedArrayPayload)) >> detail::elementShift(type));
  if (isUndefined(array))
    return array;
  auto *view = static_cast<detail::TypedArrayView *>(payload(offsetOf(array)));
  view->owner = owner;
  view->begin = static_cast<uint32_t>(begin);
  view->length = static_cast<uint32_t>(length);
  header(offsetOf(array))->reserved |= detail::kArrayView;
  return array;
}

inline bool Runtime::lengthArgument(Value value, size_t *length) {
  const double wanted = toNumber(value);
  if (!(wanted >= 0 && wanted <= UINT32_MAX) || std::floor(wanted) != wanted) {
    setError(detail::ErrorKind::RangeError, ErrorCode{89}, nullptr, 0);
    return false;
  }
  *length = static_cast<size_t>(wanted);
  return true;
}

inline Value Runtime::constructTypedArray(detail::BuiltinObject type,
                                          const Value *args, size_t argc) {
  using O = detail::BuiltinObject;
  size_t length = 0;
  if (argc == 0 || isNumber(args[0]) || type == O::ArrayBuffer)
    return argc == 0 || lengthArgument(args[0], &length)
               ? makeTypedArray(type, length)
               : undefined();
  if (typedArrayPayload(args[0]) == nullptr ||
      elementType(args[0]) != O::ArrayBuffer)
    return callBuiltin(detail::BuiltinFunction::TypedArrayFrom,
                       detail::boxed(detail::Tag::BuiltinObject,
                                     static_cast<uint8_t>(type)),
                       args, 1);
  // new Float32Array(buffer, byteOffset, length)
  const uint8_t shift = detail::elementShift(type);
  const size_t bytes = typedArrayPayload(args[0])->length;
  const size_t partial = (size_t(1) << shift) - 1U;
  size_t begin = 0;
  if (argc > 1 && !isUndefined(args[1]) && !lengthArgument(args[1], &begin))
    return undefined();
  const bool rest = argc < 3 || isUndefined(args[2]);
  if (!rest && !lengthArgument(args[2], &length))
    return undefined();
  if (begin > bytes || (begin & partial) != 0 ||
      (rest ? ((bytes - begin) & partial) != 0
            : length > (bytes - begin) >> shift)) {
    setError(detail::ErrorKind::RangeError, ErrorCode{89}, nullptr, 0);
    return undefined();
  }
  return makeArrayView(type, args[0], begin,
                       rest ? (bytes - begin) >> shift : length);
}

inline Value Runtime::makeMap() {
  const uint32_t offset = allocateBlock(detail::BlockKind::Map,
                                        sizeof(detail::ObjectPayload));
  if (offset == 0)
    return undefined();
  return detail::boxed(detail::Tag::Map, offset);
}

inline Value Runtime::makePromise() {
  const uint32_t offset = allocateBlock(detail::BlockKind::Promise,
                                        sizeof(detail::PromisePayload));
  if (offset == 0) {
    return undefined();
  }
  detail::PromisePayload *promise =
      static_cast<detail::PromisePayload *>(payload(offset));
  promise->result = undefined();
  promise->onFulfilled = undefined();
  promise->onRejected = undefined();
  promise->child = undefined();
  promise->nextJob = 0;
  promise->state = 0;
  promise->queued = 0;
  promise->job = 0;
  promise->extra = 0;
  return detail::boxed(detail::Tag::Promise, offset);
}

inline Value Runtime::rejectCurrentError() {
  if (error_.message[0] == '\0') {
    return undefined();
  }
  Value failure = takeFailure();
  Value promise = makePromise();
  if (!isUndefined(promise)) {
    adoptPromise(promise, failure, true);
  }
  return promise;
}

inline Value Runtime::makeDate(double milliseconds) {
  const uint32_t offset =
      allocateBlock(detail::BlockKind::Date, sizeof(detail::DatePayload));
  if (offset == 0) {
    return undefined();
  }
  static_cast<detail::DatePayload *>(payload(offset))->milliseconds =
      milliseconds;
  return detail::boxed(detail::Tag::Date, offset);
}

inline detail::PromisePayload *Runtime::promisePayload(Value promise) {
  const uint32_t offset = static_cast<uint32_t>(detail::payloadOf(promise));
  return detail::tagOf(promise) == detail::Tag::Promise &&
                 validOffset(offset, detail::BlockKind::Promise)
             ? static_cast<detail::PromisePayload *>(payload(offset))
             : nullptr;
}

inline const detail::PromisePayload *
Runtime::promisePayload(Value promise) const {
  return const_cast<Runtime *>(this)->promisePayload(promise);
}

inline detail::CollectionPayload *Runtime::collection(Value value) {
  const detail::Tag tag = detail::tagOf(value);
  const detail::BlockKind kind =
      tag == detail::Tag::Array
          ? detail::BlockKind::Array
          : (tag == detail::Tag::Set ? detail::BlockKind::Set
                                     : detail::BlockKind::Free);
  const uint32_t offset = static_cast<uint32_t>(detail::payloadOf(value));
  return kind != detail::BlockKind::Free && validOffset(offset, kind)
             ? static_cast<detail::CollectionPayload *>(payload(offset))
             : nullptr;
}

inline const detail::CollectionPayload *Runtime::collection(Value value) const {
  return const_cast<Runtime *>(this)->collection(value);
}

inline detail::TypedArrayPayload *
Runtime::typedArrayPayload(Value value) const {
  const uint32_t offset = static_cast<uint32_t>(detail::payloadOf(value));
  return detail::tagOf(value) == detail::Tag::TypedArray &&
                 validOffset(offset, detail::BlockKind::TypedArray)
             ? static_cast<detail::TypedArrayPayload *>(
                   const_cast<Runtime *>(this)->payload(offset))
             : nullptr;
}

inline uint8_t *Runtime::typedArrayData(Value array) const {
  const uint32_t offset = offsetOf(array);
  auto *data = static_cast<detail::TypedArrayPayload *>(
      const_cast<Runtime *>(this)->payload(offset));
  if ((header(offset)->reserved & detail::kArrayView) == 0)
    return reinterpret_cast<uint8_t *>(data + 1);
  const auto *view = static_cast<const detail::TypedArrayView *>(data);
  return typedArrayData(detail::boxed(detail::Tag::TypedArray, view->owner)) +
         view->begin;
}

inline size_t Runtime::typedArrayLength(Value value) const {
  const detail::TypedArrayPayload *data = typedArrayPayload(value);
  return data != nullptr &&
                 elementType(value) != detail::BuiltinObject::ArrayBuffer
             ? data->length
             : 0;
}

inline Value Runtime::typedArrayAt(Value value, size_t index) const {
  using O = detail::BuiltinObject;
  if (index >= typedArrayLength(value))
    return undefined();
  const uint8_t *data = typedArrayData(value);
  const O type = elementType(value);
  if (type == O::Uint8Array)
    return number(data[index]);
  const uint8_t shift = detail::elementShift(type);
  data += index << shift;
  if (type == O::Float64Array) {
    double item = 0;
    std::memcpy(&item, data, sizeof(item));
    return number(item);
  }
  if (type == O::Float32Array) {
    float item = 0;
    std::memcpy(&item, data, sizeof(item));
    return number(static_cast<double>(item));
  }
  uint32_t bits = 0; // The supported targets are all little-endian.
  std::memcpy(&bits, data, size_t(1) << shift);
  if (type == O::Int8Array)
    return number(static_cast<int8_t>(bits));
  if (type == O::Int16Array)
    return number(static_cast<int16_t>(bits));
  return number(type == O::Int32Array
                    ? static_cast<double>(static_cast<int32_t>(bits))
                    : static_cast<double>(bits));
}

inline bool Runtime::typedArraySet(Value value, size_t index, Value item) {
  using O = detail::BuiltinObject;
  const double wanted = toNumber(item);
  if (index >= typedArrayLength(value))
    return false;
  const O type = elementType(value);
  const uint8_t shift = detail::elementShift(type);
  uint8_t *data = typedArrayData(value) + (index << shift);
  if (type == O::Float64Array) {
    std::memcpy(data, &wanted, sizeof(wanted));
  } else if (type == O::Float32Array) {
    const float narrow = static_cast<float>(wanted);
    std::memcpy(data, &narrow, sizeof(narrow));
  } else {
    const uint32_t bits =
        type != O::Uint8ClampedArray ? detail::toUint32(wanted)
        : wanted > 0 ? static_cast<uint32_t>(
                           std::nearbyint(std::fmin(wanted, 255.0)))
                     : 0U;
    std::memcpy(data, &bits, size_t(1) << shift);
  }
  return true;
}

inline bool Runtime::sequenceLength(Value value, size_t *length) const {
  switch (detail::tagOf(value)) {
  case detail::Tag::Array:
  case detail::Tag::Set:
    *length = arrayLength(value);
    return true;
  case detail::Tag::String:
    *length = stringView(value).size;
    return true;
  case detail::Tag::TypedArray:
    *length = typedArrayLength(value);
    return elementType(value) != detail::BuiltinObject::ArrayBuffer;
  default:
    return false;
  }
}

inline Value Runtime::sequenceAt(Value value, size_t index) {
  if (detail::tagOf(value) == detail::Tag::TypedArray)
    return typedArrayAt(value, index);
  if (!isString(value))
    return arrayAt(value, index);
  const StringView text = stringView(value);
  return index < text.size ? makeString(text.data + index, 1) : undefined();
}

inline detail::ValuesPayload *Runtime::valuesPayload(uint32_t offset) {
  return validOffset(offset, detail::BlockKind::Values)
             ? static_cast<detail::ValuesPayload *>(payload(offset))
             : nullptr;
}

inline const detail::ValuesPayload *
Runtime::valuesPayload(uint32_t offset) const {
  return const_cast<Runtime *>(this)->valuesPayload(offset);
}

inline bool Runtime::reserveCollection(Value collectionValue,
                                       size_t capacity) {
  detail::CollectionPayload *owner = collection(collectionValue);
  if (owner == nullptr) {
    setError(ErrorCode{7}, nullptr, 0);
    return false;
  }
  detail::ValuesPayload *oldValues = valuesPayload(owner->values);
  const size_t oldCapacity = oldValues != nullptr ? oldValues->capacity : 0;
  if (capacity <= oldCapacity) {
    return true;
  }
  size_t nextCapacity = oldCapacity == 0 ? 4 : oldCapacity;
  while (nextCapacity < capacity) {
    if (nextCapacity > (UINT32_MAX / 2U)) {
      setError(ErrorCode{8}, nullptr, 0);
      return false;
    }
    nextCapacity *= 2U;
  }
  if (nextCapacity > (UINT32_MAX - sizeof(detail::ValuesPayload)) /
                         sizeof(Value)) {
    setError(ErrorCode{8}, nullptr, 0);
    return false;
  }
  const uint32_t nextOffset = allocateBlock(
      detail::BlockKind::Values,
      sizeof(detail::ValuesPayload) + nextCapacity * sizeof(Value));
  if (nextOffset == 0) {
    return false;
  }
  detail::ValuesPayload *nextValues = valuesPayload(nextOffset);
  nextValues->capacity = static_cast<uint32_t>(nextCapacity);
  if (oldValues != nullptr) {
    nextValues->length = oldValues->length;
    std::memcpy(valuesData(nextValues), valuesData(oldValues),
                oldValues->length * sizeof(Value));
  }
  owner->values = nextOffset;
  return true;
}

inline size_t Runtime::arrayLength(Value array) const {
  const detail::CollectionPayload *owner = collection(array);
  const detail::ValuesPayload *values =
      owner != nullptr ? valuesPayload(owner->values) : nullptr;
  return values != nullptr ? values->length : 0;
}

inline Value Runtime::arrayAt(Value array, size_t index) const {
  const detail::CollectionPayload *owner = collection(array);
  const detail::ValuesPayload *values =
      owner != nullptr ? valuesPayload(owner->values) : nullptr;
  return values != nullptr && index < values->length ? valuesData(values)[index]
                                                     : undefined();
}

inline bool Runtime::arraySet(Value array, size_t index, Value value) {
  detail::CollectionPayload *owner = collection(array);
  detail::ValuesPayload *values =
      owner != nullptr ? valuesPayload(owner->values) : nullptr;
  if (owner == nullptr || index >= UINT32_MAX) {
    setError(ErrorCode{9}, nullptr, 0);
    return false;
  }
  if (values == nullptr || index >= values->capacity) {
    if (!reserveCollection(array, index + 1U)) {
      return false;
    }
    values = valuesPayload(owner->values);
  }
  Value *items = valuesData(values);
  while (values->length <= index) {
    items[values->length++] = undefined();
  }
  items[index] = share(value);
  return true;
}

inline bool Runtime::collectionPush(Value collectionValue, Value value,
                                    bool unique) {
  if (unique) {
    const size_t length = arrayLength(collectionValue);
    for (size_t i = 0; i < length; i++) {
      if (strictEqual(arrayAt(collectionValue, i), value)) {
        return true;
      }
    }
  }
  const size_t length = arrayLength(collectionValue);
  return arraySet(collectionValue, length, value);
}

inline bool Runtime::arrayPush(Value array, Value value) {
  if (detail::tagOf(array) != detail::Tag::Array) {
    setError(ErrorCode{9}, nullptr, 0);
    return false;
  }
  return collectionPush(array, value, false);
}

inline bool Runtime::collectionRemoveAt(Value collectionValue, size_t index,
                                        Value *removed) {
  detail::CollectionPayload *owner = collection(collectionValue);
  detail::ValuesPayload *values =
      owner != nullptr ? valuesPayload(owner->values) : nullptr;
  if (values == nullptr || index >= values->length) {
    if (removed != nullptr) {
      *removed = undefined();
    }
    return false;
  }
  Value *items = valuesData(values);
  if (removed != nullptr) {
    *removed = items[index];
  }
  if (index + 1U < values->length) {
    std::memmove(items + index, items + index + 1U,
                 (values->length - index - 1U) * sizeof(Value));
  }
  values->length--;
  return true;
}

inline uint32_t Runtime::findOwn(uint32_t object, const char *key,
                                 size_t keyLength,
                                 uint32_t *lastProperty) const {
  PropertyCacheEntry &cached = propertySlot(object, key, keyLength);
  if (cached.object == object &&
      keyMatches(*propertyPayload(cached.property), key, keyLength))
    return cached.property;
  uint32_t last = 0;
  for (uint32_t current = objectPayload(object)->firstProperty; current != 0;
       current = propertyPayload(current)->next) {
    if (keyMatches(*propertyPayload(current), key, keyLength)) {
      cached = PropertyCacheEntry{object, current};
      return current;
    }
    last = current;
  }
  if (lastProperty != nullptr)
    *lastProperty = last;
  return 0;
}

inline uint32_t Runtime::findInherited(uint32_t object, const char *key,
                                       size_t keyLength,
                                       uint32_t *chainEnd) const {
  // An odd object offset marks a property that was found on a prototype.
  PropertyCacheEntry &cached = propertySlot(object, key, keyLength);
  if ((cached.object & ~uint32_t{1}) == object && cached.object != 0 &&
      keyMatches(*propertyPayload(cached.property), key, keyLength))
    return cached.property;
  for (uint32_t holder = object;;) {
    const detail::ObjectPayload *data = objectPayload(holder);
    for (uint32_t current = data->firstProperty; current != 0;
         current = propertyPayload(current)->next) {
      if (keyMatches(*propertyPayload(current), key, keyLength)) {
        cached = PropertyCacheEntry{
            holder == object ? object : object | 1U, current};
        return current;
      }
    }
    if (data->parent == 0) {
      if (chainEnd != nullptr)
        *chainEnd = holder;
      return 0;
    }
    holder = data->parent;
  }
}

inline uint32_t Runtime::findProperty(Value object, const char *key,
                                      size_t keyLength,
                                      uint32_t *lastProperty) const {
  const uint32_t offset = offsetOf(object);
  const detail::Tag tag = detail::tagOf(object);
  const bool valid = (tag == detail::Tag::Object &&
                      validOffset(offset, detail::BlockKind::Object)) ||
                     (tag == detail::Tag::Map &&
                      validOffset(offset, detail::BlockKind::Map));
  return valid && key != nullptr ? findOwn(offset, key, keyLength, lastProperty)
                                 : 0;
}

inline uint32_t Runtime::internKey(const char *key, size_t keyLength) {
  uint32_t hash = static_cast<uint32_t>(keyLength);
  for (size_t i = 0; i < keyLength; i++)
    hash = hash * 31U + static_cast<uint8_t>(key[i]);
  uint32_t &cached = keyCache_[(hash ^ (hash >> 8U)) % kKeyCacheEntries];
  if (cached != 0) {
    const StringView text =
        stringView(detail::boxed(detail::Tag::String, cached));
    if (text.size == keyLength &&
        (keyLength == 0 || std::memcmp(text.data, key, keyLength) == 0))
      return cached;
  }
  const Value created = share(makeString(key, keyLength));
  if (!isString(created))
    return 0;
  cached = static_cast<uint32_t>(detail::payloadOf(created));
  return cached;
}

inline uint32_t Runtime::appendProperty(uint32_t object, uint32_t lastProperty,
                                        uint32_t key, Value value) {
  if (key == 0)
    return 0;
  const uint32_t offset = allocateBlock(detail::BlockKind::Property,
                                        sizeof(detail::PropertyPayload));
  if (offset == 0)
    return 0;
  detail::PropertyPayload *property = propertyPayload(offset);
  property->key = key;
  property->value = share(value);
  if (lastProperty != 0) {
    propertyPayload(lastProperty)->next = offset;
  } else {
    objectPayload(object)->firstProperty = offset;
  }
  if (header(object)->kind == detail::BlockKind::Object &&
      isSymbol(stringView(keyValue(*property))))
    header(offset)->reserved = 1;
  // The new property may hide an inherited one that is cached for the object,
  // or for any object below it.
  if (header(object)->kind == detail::BlockKind::Object &&
      (header(object)->reserved & detail::kIsPrototype) != 0) {
    clearPropertyCache();
  } else {
    const StringView text = stringView(keyValue(*property));
    propertySlot(object, text.data, text.size) =
        PropertyCacheEntry{object, offset};
  }
  return offset;
}

inline bool Runtime::objectSet(Value object, const char *key, size_t keyLength,
                               Value value) {
  const detail::Tag tag = detail::tagOf(object);
  if ((tag != detail::Tag::Object && tag != detail::Tag::Map) ||
      key == nullptr) {
    setError(ErrorCode{10}, nullptr, 0);
    return false;
  }
  uint32_t lastProperty = 0;
  const uint32_t existing =
      findProperty(object, key, keyLength, &lastProperty);
  if (existing != 0) {
    propertyPayload(existing)->value = share(value);
    return true;
  }
  return appendProperty(offsetOf(object), lastProperty,
                        internKey(key, keyLength), value) != 0;
}

inline bool Runtime::mapSet(Value map, Value key, Value value) {
  if (detail::tagOf(map) != detail::Tag::Map) {
    setError(ErrorCode{107}, nullptr, 0);
    return false;
  }
  uint32_t lastProperty = 0;
  const uint32_t existing = findEntry(map, &key, &lastProperty);
  if (error_.message[0] != '\0')
    return false;
  if (existing != 0) {
    propertyPayload(existing)->value = share(value);
    return true;
  }
  if (!isWeak(map))
    return appendProperty(offsetOf(map), lastProperty, offsetOf(share(key)),
                          value) != 0;
  const uint32_t fields = requireFields(key);
  const uint32_t entry =
      fields != 0 ? allocateBlock(detail::BlockKind::Property,
                                  sizeof(detail::PropertyPayload))
                  : 0;
  if (entry == 0) {
    if (error_.message[0] == '\0')
      setError(detail::ErrorKind::TypeError, ErrorCode{107}, nullptr, 0);
    return false;
  }
  header(entry)->reserved = 1;
  // In front of the ordinary properties, where it is found at once.
  *propertyPayload(entry) = {objectPayload(fields)->firstProperty,
                             offsetOf(map), share(value)};
  objectPayload(fields)->firstProperty = entry;
  return true;
}

// Replaces a value by what nextItem() can step through: itself, or the iterator
// it creates.
inline bool Runtime::openIterable(Value &value) {
  size_t length = 0;
  const bool map = detail::tagOf(value) == detail::Tag::Map;
  if (isSequence(value, &length) || (map && !isWeak(value)))
    return true;
  if (isObjectLike(value) && !map) {
    const Value method = getProperty(value, "\xFFiterator", 9);
    if (isCallable(method)) {
      value = callValue(method, value, nullptr, 0);
      if (isObjectLike(value))
        return true;
    }
  }
  if (error_.message[0] == '\0')
    setError(detail::ErrorKind::TypeError, ErrorCode{226}, nullptr, 0);
  return false;
}

// Items must be read in order from a zero cursor. A Map fills the array already
// in `item`, if any, so a loop that never exposes the pair can reuse it.
inline bool Runtime::nextItem(Value iterable, size_t index, uint32_t &cursor,
                              Value *item) {
  size_t length = 0;
  if (isSequence(iterable, &length)) {
    if (index >= length)
      return false;
    *item = sequenceAt(iterable, index);
    return true;
  }
  if (detail::tagOf(iterable) == detail::Tag::Map) {
    Value key;
    Value value;
    if (!nextProperty(iterable, cursor, &key, &value))
      return false;
    if (detail::tagOf(*item) != detail::Tag::Array)
      *item = makeArray(2);
    return arraySet(*item, 0, key) && arraySet(*item, 1, value);
  }
  const Value step =
      callValue(getProperty(iterable, "next", 4), iterable, nullptr, 0);
  if (error_.message[0] != '\0' || isTruthy(getProperty(step, "done", 4)))
    return false;
  *item = getProperty(step, "value", 5);
  return error_.message[0] == '\0';
}

// All items of an iterable: the value itself if they can be read by index, or
// else an array.
inline Value Runtime::listOf(Value value) {
  size_t length = 0;
  if (isSequence(value, &length))
    return value;
  if (!openIterable(value))
    return undefined();
  if (isSequence(value, &length))
    return value;
  const Value list = makeArray();
  uint32_t cursor = 0;
  for (Value item; nextItem(value, 0, cursor, &item); item = Value{})
    if (!arrayPush(list, item))
      break;
  return error_.message[0] == '\0' ? list : undefined();
}

// Finds a Map entry: objects by identity, other keys by their text, which then
// replaces them.
inline uint32_t Runtime::findEntry(Value map, Value *key,
                                   uint32_t *lastProperty) {
  uint32_t offset = offsetOf(*key);
  uint32_t holder = offsetOf(map);
  if (isWeak(map)) {
    offset = holder;
    holder = fieldsOf(*key);
    if (holder == 0)
      return 0;
  } else if (!detail::isObjectBlock(detail::tagOf(*key))) {
    *key = toStringValue(*key);
    const StringView text = stringView(*key);
    return findProperty(map, text.data, text.size, lastProperty);
  }
  uint32_t at = objectPayload(holder)->firstProperty;
  while (at != 0 && propertyPayload(at)->key != offset) {
    if (lastProperty != nullptr)
      *lastProperty = at;
    at = propertyPayload(at)->next;
  }
  return at;
}

inline bool Runtime::deleteProperty(Value object, const char *key,
                                    size_t keyLength) {
  const uint32_t found = findProperty(object, key, keyLength);
  if (found != 0)
    unlinkProperty(offsetOf(object), found);
  return true;
}

inline void Runtime::unlinkProperty(uint32_t object, uint32_t property) {
  uint32_t *link = &objectPayload(object)->firstProperty;
  while (*link != 0 && *link != property)
    link = &propertyPayload(*link)->next;
  // The block and its link stay intact for a cursor standing on it; the
  // missing key marks it as deleted and the collector reclaims it.
  detail::PropertyPayload *data = propertyPayload(property);
  *link = data->next;
  data->key = 0;
  data->value = undefined();
}

inline bool Runtime::copyObjectProperties(Value target, Value source) {
  source = plain(source);
  if (detail::tagOf(target) != detail::Tag::Object &&
      detail::tagOf(target) != detail::Tag::Map)
    return false;
  const detail::Tag tag = detail::tagOf(source);
  const bool map = detail::tagOf(target) == detail::Tag::Map;
  if (tag == detail::Tag::Object || (map && tag == detail::Tag::Map)) {
    uint32_t cursor = 0;
    Value key;
    Value item;
    while (nextProperty(source, cursor, &key, &item)) {
      const StringView text = stringView(key);
      if (map ? !mapSet(target, key, item)
              : !objectSet(target, text.data, text.size, item))
        return false;
    }
    return error_.message[0] == '\0';
  }
  size_t length = 0;
  if (tag != detail::Tag::Set && sequenceLength(source, &length)) {
    for (size_t i = 0; i < length; i++) {
      char key[24];
      const int count = std::snprintf(key, sizeof(key), "%lu",
                                      static_cast<unsigned long>(i));
      if (count < 0 || !objectSet(target, key, static_cast<size_t>(count),
                                  sequenceAt(source, i)))
        return false;
    }
  }
  return error_.message[0] == '\0';
}

inline Value Runtime::objectGet(Value object, const char *key,
                                size_t keyLength) const {
  if (key == nullptr)
    return undefined();
  object = proxyTarget(object);
  if (detail::tagOf(object) == detail::Tag::Map) {
    const uint32_t found = findProperty(object, key, keyLength);
    return found != 0 ? propertyPayload(found)->value : undefined();
  }
  // Getters do not run here; only scripts see them.
  const uint32_t fields = fieldsOf(object);
  const uint32_t found =
      fields != 0 ? findInherited(fields, key, keyLength) : 0;
  if (found != 0) {
    const Value value = propertyPayload(found)->value;
    return detail::isInternal(value) ? undefined() : value;
  }
  if (const detail::ErrorPayload *data = errorPayload(object)) {
    if (keyLength == 4 && std::memcmp(key, "name", 4) == 0)
      return data->name;
    if (keyLength == 7 && std::memcmp(key, "message", 7) == 0)
      return data->message;
  }
  return undefined();
}

inline size_t Runtime::objectPropertyCount(Value object) const {
  const detail::Tag tag = detail::tagOf(object);
  if (tag != detail::Tag::Object && tag != detail::Tag::Map) {
    return 0;
  }
  const uint32_t offset = static_cast<uint32_t>(detail::payloadOf(object));
  const detail::BlockKind kind = tag == detail::Tag::Map
                                     ? detail::BlockKind::Map
                                     : detail::BlockKind::Object;
  if (!validOffset(offset, kind)) {
    return 0;
  }
  size_t count = 0;
  uint32_t property = static_cast<const detail::ObjectPayload *>(payload(offset))
                          ->firstProperty;
  while (property != 0 && validOffset(property, detail::BlockKind::Property)) {
    count += header(property)->reserved == 0 ? 1U : 0U;
    property = propertyPayload(property)->next;
  }
  return count;
}

// Steps to the next visible key without reading its value, which might run a
// getter.
inline bool Runtime::nextKey(uint32_t object, uint32_t &cursor,
                             Value *key) const {
  if (cursor != 0 && !validOffset(cursor, detail::BlockKind::Property))
    return false;
  for (uint32_t property = cursor != 0 ? propertyPayload(cursor)->next
                                       : objectPayload(object)->firstProperty;
       property != 0; property = propertyPayload(property)->next) {
    const detail::PropertyPayload *item = propertyPayload(property);
    if (item->key == 0 || header(property)->reserved != 0)
      continue; // Hidden, or deleted while the cursor stood in front of it.
    cursor = property;
    *key = keyValue(*item);
    return true;
  }
  return false;
}

inline bool Runtime::nextProperty(Value object, uint32_t &cursor, Value *key,
                                  Value *value) const {
  const uint32_t offset = offsetOf(object);
  const detail::Tag tag = detail::tagOf(object);
  if ((tag != detail::Tag::Object ||
       !validOffset(offset, detail::BlockKind::Object)) &&
      (tag != detail::Tag::Map || !validOffset(offset, detail::BlockKind::Map)))
    return false;
  if (!nextKey(offset, cursor, key))
    return false;
  *value = propertyPayload(cursor)->value;
  if (detail::isInternal(*value))
    *value = const_cast<Runtime *>(this)->readProperty(cursor, object);
  return true;
}

// Where a type that is not a plain object keeps its own fields and prototype,
// or null when it cannot have any.
inline uint32_t *Runtime::extraSlot(Value value) const {
  const uint32_t offset = offsetOf(value);
  void *data = const_cast<Runtime *>(this)->payload(offset);
  switch (detail::tagOf(value)) {
  case detail::Tag::Array:
  case detail::Tag::Set:
    return collection(value) != nullptr
               ? &static_cast<detail::CollectionPayload *>(data)->extra
               : nullptr;
  case detail::Tag::TypedArray:
    return validOffset(offset, detail::BlockKind::TypedArray)
               ? &static_cast<detail::TypedArrayPayload *>(data)->extra
               : nullptr;
  case detail::Tag::Map:
    return validOffset(offset, detail::BlockKind::Map)
               ? &static_cast<detail::ObjectPayload *>(data)->parent
               : nullptr;
  case detail::Tag::Error:
    return validOffset(offset, detail::BlockKind::Error)
               ? &static_cast<detail::ErrorPayload *>(data)->extra
               : nullptr;
  case detail::Tag::Function:
    return validOffset(offset, detail::BlockKind::Function)
               ? &static_cast<detail::FunctionPayload *>(data)->extra
               : nullptr;
  case detail::Tag::Promise:
    return validOffset(offset, detail::BlockKind::Promise)
               ? &static_cast<detail::PromisePayload *>(data)->extra
               : nullptr;
  default:
    return nullptr;
  }
}

// The object block that holds a value's fields, or 0 while there is none.
inline uint32_t Runtime::fieldsOf(Value value) const {
  if (detail::tagOf(value) == detail::Tag::Object)
    return validOffset(offsetOf(value), detail::BlockKind::Object)
               ? offsetOf(value)
               : 0;
  const uint32_t *slot = extraSlot(value);
  return slot != nullptr ? *slot : 0;
}

inline uint32_t Runtime::requireFields(Value value) {
  uint32_t *slot = extraSlot(value);
  if (slot == nullptr || *slot != 0)
    return fieldsOf(value);
  const Value created = makeObject();
  if (!isUndefined(created))
    *slot = offsetOf(created);
  return *slot;
}

inline detail::BuiltinObject Runtime::builtinType(Value value) const {
  using O = detail::BuiltinObject;
  switch (detail::tagOf(value)) {
  case detail::Tag::NumberNaN:
    return O::Number;
  case detail::Tag::Boolean:
    return O::Boolean;
  case detail::Tag::String:
    return O::String;
  case detail::Tag::Array:
    return O::Array;
  case detail::Tag::Set:
    return O::Set;
  case detail::Tag::Map:
    return O::Map;
  case detail::Tag::TypedArray:
    return elementType(value);
  case detail::Tag::Promise:
    return O::Promise;
  case detail::Tag::Date:
    return O::Date;
  case detail::Tag::Error:
    return O::Error;
  default:
    return isCallable(value) ? O::Function : O::Object;
  }
}

// The built-in type at the end of a prototype chain.
inline detail::BuiltinObject Runtime::builtinType(uint32_t object) const {
  const uint16_t type =
      static_cast<uint16_t>(header(object)->reserved >> detail::kBuiltinShift);
  return type != 0 ? static_cast<detail::BuiltinObject>(type - 1U)
                   : detail::BuiltinObject::Object;
}

inline uint32_t Runtime::builtinPrototype(detail::BuiltinObject type) {
  using O = detail::BuiltinObject;
  if (detail::isNamespace(type))
    return 0;
  if (type >= O::TypeError && type <= O::UriError)
    type = O::Error;
  if (type > O::Uint8Array)
    type = O::Uint8Array;
  uint32_t &prototype = prototypes_[static_cast<size_t>(type)];
  if (prototype == 0) {
    const Value created = makeObject();
    if (isUndefined(created))
      return 0;
    prototype = offsetOf(created);
    header(prototype)->reserved = static_cast<uint16_t>(
        ((static_cast<uint32_t>(type) + 1U) << detail::kBuiltinShift) |
        detail::kIsPrototype);
  }
  return prototype;
}

// The object that `new function` gives its instances as prototype, or 0.
inline uint32_t Runtime::functionPrototype(Value function) {
  if (detail::tagOf(function) == detail::Tag::BuiltinObject)
    return builtinPrototype(
        static_cast<detail::BuiltinObject>(detail::payloadOf(function)));
  detail::FunctionPayload *data = functionPayload(function);
  if (data == nullptr ||
      (data->flags & (detail::kArrowFunction | detail::kMethod |
                      detail::kAsyncFunction | detail::kBoundFunction)) != 0)
    return 0;
  if (data->home == 0) {
    const Value created = makeObject();
    if (isUndefined(created))
      return 0;
    data->home = offsetOf(created);
    header(data->home)->reserved |= detail::kIsPrototype;
    defineHidden(data->home, "constructor", 11, function);
  }
  return data->home;
}

// The fields object of a value's prototype, or 0 for none.
inline uint32_t Runtime::prototypeOf(Value value) {
  value = proxyTarget(value);
  const uint32_t fields = fieldsOf(value);
  if (fields != 0) {
    if (objectPayload(fields)->parent != 0)
      return objectPayload(fields)->parent;
    if ((header(fields)->reserved & detail::kNoPrototype) != 0 ||
        fields == prototypes_[static_cast<size_t>(
                      detail::BuiltinObject::Object)])
      return 0;
  }
  return builtinPrototype(builtinType(value));
}

inline void Runtime::linkPrototype(uint32_t object, uint32_t prototype) {
  objectPayload(object)->parent = prototype;
  header(object)->reserved &= static_cast<uint16_t>(~detail::kNoPrototype);
  if (prototype != 0)
    header(prototype)->reserved |= detail::kIsPrototype;
  clearPropertyCache();
}

inline bool Runtime::setPrototype(Value value, Value prototype) {
  const bool none = detail::tagOf(prototype) == detail::Tag::Null;
  const uint32_t fields = requireFields(value);
  // Functions may follow a built-in type such as Error, which has no fields.
  const bool builtin = detail::tagOf(value) == detail::Tag::Function &&
                       detail::tagOf(prototype) == detail::Tag::BuiltinObject;
  uint32_t parent = none || builtin ? 0 : requireFields(prototype);
  bool valid = fields != 0 && (none || builtin || parent != 0);
  for (uint32_t at = parent; valid && at != 0; at = objectPayload(at)->parent)
    valid = at != fields; // A loop would never end a lookup.
  if (!valid) {
    if (error_.message[0] == '\0')
      setError(detail::ErrorKind::TypeError, ErrorCode{253}, nullptr, 0);
    return false;
  }
  linkPrototype(fields, parent);
  if (none)
    header(fields)->reserved |= detail::kNoPrototype;
  // A class finds its parent constructor here, see superCall().
  if (detail::tagOf(value) == detail::Tag::Function)
    return defineHidden(fields, " super", 6, prototype);
  return true;
}

inline bool Runtime::isErrorLike(Value value) const {
  return detail::tagOf(value) == detail::Tag::Error ||
         inherits(value, detail::BuiltinObject::Error);
}

inline bool Runtime::inherits(Value value, detail::BuiltinObject type) const {
  if (detail::tagOf(value) != detail::Tag::Object)
    return false;
  uint32_t end = fieldsOf(value);
  while (end != 0 && objectPayload(end)->parent != 0)
    end = objectPayload(end)->parent;
  return end != 0 && builtinType(end) == type;
}

inline bool Runtime::instanceOf(Value value, Value constructor) {
  using O = detail::BuiltinObject;
  value = proxyTarget(value);
  if (const detail::FunctionPayload *function = functionPayload(constructor)) {
    if ((function->flags & detail::kBoundFunction) != 0)
      return instanceOf(value, functionCaptures(function)[0].value);
    const uint32_t prototype =
        (function->flags & (detail::kArrowFunction | detail::kMethod)) == 0
            ? function->home
            : 0;
    const uint32_t fields = fieldsOf(value);
    uint32_t at = fields != 0 ? objectPayload(fields)->parent : 0;
    while (at != 0 && at != prototype)
      at = objectPayload(at)->parent;
    return at != 0;
  }
  const O type = static_cast<O>(detail::payloadOf(constructor));
  if (detail::tagOf(constructor) != detail::Tag::BuiltinObject ||
      detail::isNamespace(type)) {
    setError(detail::ErrorKind::TypeError, ErrorCode{230}, nullptr, 0);
    return false;
  }
  if (type == O::Object)
    return isObjectLike(value);
  if (type >= O::Error && type <= O::UriError) {
    if (!isErrorLike(value) || type == O::Error)
      return isErrorLike(value);
    const detail::ErrorPayload *data = errorPayload(value);
    const char *expected = detail::errorKindName(static_cast<detail::ErrorKind>(
        static_cast<uint8_t>(type) - static_cast<uint8_t>(O::Error)));
    const StringView name =
        data != nullptr ? stringView(data->name) : StringView{};
    return name.size == std::strlen(expected) &&
           std::memcmp(name.data, expected, name.size) == 0;
  }
  if (builtinType(value) == type || type >= O::Uint8Array)
    return builtinType(value) == type;
  uint32_t end = fieldsOf(value);
  while (end != 0 && objectPayload(end)->parent != 0)
    end = objectPayload(end)->parent;
  return end != 0 && builtinType(end) == type;
}

inline int Runtime::findBinding(NameRef name) const {
  auto matches = [name](const detail::Binding &binding) {
    return binding.name != nullptr && binding.nameLength == name.length &&
           std::memcmp(binding.name, name.data, name.length) == 0;
  };
  const size_t cacheSlot =
      ((reinterpret_cast<uintptr_t>(name.data) >> 2U) ^ name.owner ^
       name.length) &
      (kLookupCacheEntries - 1U);
  BindingCacheEntry &cached = bindingCache_[cacheSlot];
  if (cached.name == name.data && cached.owner == name.owner &&
      cached.length == name.length && cached.bindingCount == bindingCount_ &&
      cached.frameBase == frameBase_ && cached.index >= 0 &&
      static_cast<uint16_t>(cached.index) < bindingCount_) {
    const detail::Binding &binding = bindings_[cached.index];
    const uint32_t requester = name.owner != 0 ? name.owner : entrySource_;
    const bool local = callDepth_ != 0 && cached.index >= frameBase_;
    if (matches(binding) &&
        (local || !isModuleSource(binding.nameOwner) ||
         binding.nameOwner == requester)) {
      return cached.index;
    }
  }
  if (callDepth_ != 0) {
    for (size_t i = bindingCount_; i > frameBase_; i--) {
      if (matches(bindings_[i - 1U])) {
        const int found = static_cast<int>(i - 1U);
        cached = BindingCacheEntry{
            name.data, name.owner, bindingCount_, frameBase_, name.length,
            static_cast<int16_t>(found)};
        return found;
      }
    }
  }
  const uint32_t requester = name.owner != 0 ? name.owner : entrySource_;
  const size_t globalLimit =
      callDepth_ == 0 ? bindingCount_ : globalBindingCount_;
  for (size_t i = globalLimit; i > 0; i--) {
    const detail::Binding &binding = bindings_[i - 1U];
    if (matches(binding) &&
        (!isModuleSource(binding.nameOwner) ||
         binding.nameOwner == requester)) {
      const int found = static_cast<int>(i - 1U);
      cached = BindingCacheEntry{
          name.data, name.owner, bindingCount_, frameBase_, name.length,
          static_cast<int16_t>(found)};
      return found;
    }
  }
  return -1;
}

inline bool Runtime::pushBinding(NameRef name, Value value, uint8_t constant) {
  if (bindingCount_ >= options_.maxBindings) {
    setError(ErrorCode{12}, nullptr, 0);
    return false;
  }
  detail::Binding &binding = bindings_[bindingCount_++];
  binding.name = name.data;
  binding.nameLength = name.length;
  binding.nameOwner = name.owner;
  binding.value = share(value);
  binding.constant = constant;
  binding.scopeDepth = static_cast<uint8_t>(scopeDepth_ > 255U ? 255U
                                                               : scopeDepth_);
  if (callDepth_ == 0 && scopeDepth_ == 0)
    globalBindingCount_ = bindingCount_;
  return true;
}

// Finds a variable declared in the current scope itself, or returns -1.
inline int Runtime::findInScope(NameRef name) const {
  const bool globalModuleBinding =
      callDepth_ == 0 && scopeDepth_ == 0 && isModuleSource(name.owner);
  for (size_t i = bindingCount_; i > frameBase_; i--) {
    const detail::Binding &binding = bindings_[i - 1U];
    if (globalModuleBinding && binding.nameOwner != name.owner) {
      continue;
    }
    if (binding.scopeDepth == scopeDepth_ && binding.nameLength == name.length &&
        std::memcmp(binding.name, name.data, name.length) == 0) {
      return static_cast<int>(i - 1U);
    }
  }
  return -1;
}

inline bool Runtime::defineBinding(NameRef name, Value value, bool constant) {
  const int existing = findInScope(name);
  if (existing < 0)
    return pushBinding(name, value, constant ? 1U : 0U);
  const size_t index = static_cast<size_t>(existing);
  if (detail::tagOf(bindingValue(index)) != detail::Tag::Uninitialized) {
    setError(ErrorCode{11}, nullptr, 0);
    return false;
  }
  storeBinding(index, value); // Hoisted: this is its declaration.
  return true;
}

inline bool Runtime::assignBinding(size_t index, Value value) {
  if (index >= bindingCount_) {
    setError(detail::ErrorKind::ReferenceError, ErrorCode{13}, nullptr, 0);
    return false;
  }
  detail::Binding &binding = bindings_[index];
  if (binding.constant == 0 && !detail::isInternal(binding.value)) {
    binding.value = share(value);
    return true;
  }
  if (detail::isInternal(binding.value) &&
      detail::tagOf(bindingValue(index)) == detail::Tag::Uninitialized) {
    setError(detail::ErrorKind::ReferenceError, ErrorCode{248}, nullptr, 0);
    return false;
  }
  if (binding.constant != 0) {
    setError(detail::ErrorKind::TypeError, ErrorCode{14}, nullptr, 0);
    return false;
  }
  storeBinding(index, value);
  return true;
}

inline Value Runtime::cellValue(Value value) const {
  const uint32_t offset = static_cast<uint32_t>(detail::payloadOf(value));
  return detail::tagOf(value) == detail::Tag::Cell &&
                 validOffset(offset, detail::BlockKind::Cell)
             ? static_cast<const detail::CellPayload *>(payload(offset))->value
             : value;
}

inline void Runtime::storeBinding(size_t index, Value value) {
  Value &slot = bindings_[index].value;
  if (detail::tagOf(slot) == detail::Tag::Cell) {
    static_cast<detail::CellPayload *>(
        payload(static_cast<uint32_t>(detail::payloadOf(slot))))
        ->value = share(value);
  } else {
    slot = share(value);
  }
}

inline Value Runtime::makeCell(Value value) {
  const uint32_t offset =
      allocateBlock(detail::BlockKind::Cell, sizeof(detail::CellPayload));
  if (offset == 0)
    return undefined();
  static_cast<detail::CellPayload *>(payload(offset))->value = value;
  return detail::boxed(detail::Tag::Cell, offset);
}

// Each pass of a `for (let ...)` loop has its own variables, which only shows
// once a closure holds one of them.
inline void Runtime::renewCells(size_t firstBinding) {
  for (size_t i = firstBinding; i < bindingCount_; i++) {
    if (detail::tagOf(bindings_[i].value) != detail::Tag::Cell)
      continue;
    const Value cell = makeCell(share(bindingValue(i)));
    if (error_.message[0] != '\0')
      return;
    bindings_[i].value = cell;
  }
}

// `var`: belongs to the function, and declaring it again just assigns to it.
// A null value declares without initializing.
inline bool Runtime::defineVariable(NameRef name, const Value *value) {
  const uint8_t functionScope = callDepth_ != 0 ? 1U : 0U;
  for (size_t i = bindingCount_; i > frameBase_; i--) {
    const detail::Binding &binding = bindings_[i - 1U];
    if (binding.scopeDepth == functionScope && binding.constant == 0 &&
        binding.nameOwner == name.owner && binding.nameLength == name.length &&
        std::memcmp(binding.name, name.data, name.length) == 0) {
      return value == nullptr || assignBinding(i - 1U, *value);
    }
  }
  return defineBinding(name, value != nullptr ? *value : undefined(), false);
}

inline uint16_t Runtime::enterScope() {
  scopeDepth_++;
  return bindingCount_;
}

inline void Runtime::leaveScope(uint16_t marker) {
  if (marker >= frameBase_ && marker <= bindingCount_) {
    bindingCount_ = marker;
  }
  if (scopeDepth_ > 0) {
    scopeDepth_--;
  }
}

inline Value Runtime::builtinGlobal(NameRef name) const {
  auto equals = [name](const char *text) {
    const size_t length = std::strlen(text);
    return length == name.length &&
           std::memcmp(name.data, text, name.length) == 0;
  };
  if (equals("require")) {
    if (moduleForSource(name.owner) != nullptr)
      return detail::boxed(detail::Tag::BuiltinFunction,
                           static_cast<uint16_t>(
                               detail::BuiltinFunction::Require));
  } else if (equals("module")) {
    if (const detail::ModulePayload *module = moduleForSource(name.owner))
      return module->moduleObject;
  } else if (equals("exports")) {
    if (const detail::ModulePayload *module = moduleForSource(name.owner))
      return module->exportsAlias;
  }
  if (equals("undefined"))
    return undefined();
  if (equals("NaN"))
    return detail::boxed(detail::Tag::NumberNaN);
  if (equals("Infinity"))
    return number(std::numeric_limits<double>::infinity());
  for (size_t i = 0; i < detail::kBuiltinObjects; i++) {
    if (equals(detail::builtinName(static_cast<detail::BuiltinObject>(i))))
      return detail::boxed(detail::Tag::BuiltinObject, i);
  }
  if (equals("WeakMap") || equals("WeakSet"))
    return detail::boxed(
        detail::Tag::BuiltinObject,
        static_cast<uint32_t>(detail::BuiltinObject::Map) |
            (equals("WeakMap") ? detail::kWeakMapType : detail::kWeakSetType));
  return detail::findBuiltin("parseInt parseFloat isNaN isFinite",
                             detail::BuiltinFunction::ParseInt, name.data,
                             name.length);
}

inline Value Runtime::processEnvironment() {
  if (processEnv_ != 0)
    return detail::boxed(detail::Tag::Object, processEnv_);
  Value environment = makeObject();
  if (isUndefined(environment))
    return environment;
  Value nodeEnvironment = makeString("production");
  if (error_.message[0] == '\0' &&
      objectSet(environment, "NODE_ENV", nodeEnvironment))
    processEnv_ = static_cast<uint32_t>(detail::payloadOf(environment));
  return environment;
}

inline Value Runtime::processArguments() {
  if (processArgv_ != 0)
    return detail::boxed(detail::Tag::Array, processArgv_);
  Value arguments = makeArray(2);
  if (isUndefined(arguments))
    return arguments;
  Value executable = makeString("pocketinkjs");
  if (error_.message[0] != '\0' || !arrayPush(arguments, executable))
    return arguments;
  if (const detail::ModulePayload *module = moduleForSource(entrySource_))
    if (!arrayPush(arguments, module->path))
      return arguments;
  processArgv_ = static_cast<uint32_t>(detail::payloadOf(arguments));
  return arguments;
}

inline Value Runtime::processCwd() {
  if (const detail::ModulePayload *module = moduleForSource(entrySource_)) {
    const StringView path = stringView(module->path);
    if (path.data != nullptr) {
      size_t length = path.size;
      while (length > 0 && path.data[length - 1U] != '/')
        length--;
      if (length == 0)
        return makeString("/");
      if (length > 1)
        length--;
      return makeString(path.data, length);
    }
  }
  return makeString("/");
}

inline detail::ModulePayload *Runtime::moduleForSource(uint32_t source) {
  uint32_t current = moduleHead_;
  while (current != 0 && validOffset(current, detail::BlockKind::Module)) {
    auto *module = static_cast<detail::ModulePayload *>(payload(current));
    if (module->source == source && source != 0)
      return module;
    current = module->next;
  }
  return nullptr;
}

inline const detail::ModulePayload *
Runtime::moduleForSource(uint32_t source) const {
  uint32_t current = moduleHead_;
  while (current != 0 && validOffset(current, detail::BlockKind::Module)) {
    const auto *module =
        static_cast<const detail::ModulePayload *>(payload(current));
    if (module->source == source && source != 0)
      return module;
    current = module->next;
  }
  return nullptr;
}

inline detail::ModulePayload *Runtime::moduleForPath(const char *path,
                                                     size_t length) {
  uint32_t current = moduleHead_;
  while (current != 0 && validOffset(current, detail::BlockKind::Module)) {
    auto *module = static_cast<detail::ModulePayload *>(payload(current));
    const StringView stored = stringView(module->path);
    if (stored.size == length && stored.data != nullptr &&
        std::memcmp(stored.data, path, length) == 0) {
      return module;
    }
    current = module->next;
  }
  return nullptr;
}

inline Value Runtime::moduleExports(
    const detail::ModulePayload &module) const {
  return objectGet(module.moduleObject, "exports", 7);
}

inline detail::ModulePayload *Runtime::createModule(Value path,
                                                    uint32_t source) {
  if (!isString(path) || moduleCount_ >= options_.maxModules) {
    setError(ErrorCode{237}, nullptr, 0);
    return nullptr;
  }
  Value exports = makeObject();
  Value moduleObject = makeObject();
  if (error_.message[0] != '\0' ||
      !objectSet(moduleObject, "exports", 7, exports)) {
    return nullptr;
  }
  const uint32_t offset = allocateBlock(detail::BlockKind::Module,
                                        sizeof(detail::ModulePayload));
  if (offset == 0)
    return nullptr;
  auto *module = static_cast<detail::ModulePayload *>(payload(offset));
  module->path = share(path);
  module->moduleObject = moduleObject;
  module->exportsAlias = exports;
  module->failure = undefined();
  module->source = source;
  module->next = moduleHead_;
  module->state = 0;
  if (source != 0 && validOffset(source, detail::BlockKind::Source))
    header(source)->reserved = 1;
  moduleHead_ = offset;
  moduleCount_++;
  return module;
}

inline bool Runtime::setModuleExport(uint32_t source, const char *name,
                                     size_t length, Value value) {
  detail::ModulePayload *module = moduleForSource(source);
  if (module == nullptr) {
    setError(ErrorCode{242}, nullptr, 0);
    return false;
  }
  return objectSet(moduleExports(*module), name, length, value);
}

inline bool Runtime::assignModuleExportsAlias(uint32_t source, Value value) {
  detail::ModulePayload *module = moduleForSource(source);
  if (module == nullptr) {
    setError(ErrorCode{242}, nullptr, 0);
    return false;
  }
  module->exportsAlias = share(value);
  return true;
}

inline void Runtime::cacheModuleFailure(detail::ModulePayload &module) {
  if (error_.message[0] != '\0')
    module.failure = share(makeString(error_.message));
  module.state = 2;
}

inline Value Runtime::requireModule(Value request, uint32_t importerSource) {
  if (!isString(request))
    return fail(ErrorCode{234});
  const detail::ModulePayload *importer = moduleForSource(importerSource);
  const StringView requestText = stringView(request);
  if (importer == nullptr || requestText.size == 0 ||
      std::memchr(requestText.data, '\0', requestText.size) != nullptr)
    return fail(ErrorCode{234});
  if (options_.resolveModule == nullptr || options_.readModule == nullptr)
    return fail(ErrorCode{233});

  constexpr size_t kResolvedCapacity = 256;
  char resolved[kResolvedCapacity] = {};
  const StringView importerPath = stringView(importer->path);
  if (!options_.resolveModule(importerPath.data, requestText.data, resolved,
                              sizeof(resolved), options_.moduleUserData)) {
    return fail(ErrorCode{235});
  }
  size_t resolvedLength = 0;
  while (resolvedLength < sizeof(resolved) && resolved[resolvedLength] != '\0')
    resolvedLength++;
  if (resolvedLength == 0 || resolvedLength == sizeof(resolved))
    return fail(ErrorCode{236});

  if (detail::ModulePayload *cached =
          moduleForPath(resolved, resolvedLength)) {
    if (cached->state == 2)
      return raiseException(cached->failure);
    return moduleExports(*cached);
  }
  if (callDepth_ != 0 || scopeDepth_ != 0)
    return fail(ErrorCode{238});
  if (moduleCount_ >= options_.maxModules)
    return fail(ErrorCode{237});

  Value path = makeString(resolved, resolvedLength);
  if (error_.message[0] != '\0')
    return undefined();
  detail::ModulePayload *module = createModule(path, 0);
  if (module == nullptr)
    return undefined();

  size_t sourceBytes = 0;
  if (!options_.readModule(resolved, nullptr, &sourceBytes,
                           options_.moduleUserData)) {
    setError(ErrorCode{239}, nullptr, 0);
    cacheModuleFailure(*module);
    return undefined();
  }
  if (sourceBytes > options_.maxModuleSourceBytes || sourceBytes > UINT32_MAX) {
    setError(ErrorCode{240}, nullptr, 0);
    cacheModuleFailure(*module);
    return undefined();
  }
  if (sourceBytes > options_.maxImportedSourceBytes -
                        (importedSourceBytes_ < options_.maxImportedSourceBytes
                             ? importedSourceBytes_
                             : options_.maxImportedSourceBytes)) {
    setError(ErrorCode{241}, nullptr, 0);
    cacheModuleFailure(*module);
    return undefined();
  }

  char *sourceDataOut = nullptr;
  Value sourceValue = makeTextBlock(detail::BlockKind::Source,
                                    detail::Tag::Source, nullptr, sourceBytes,
                                    &sourceDataOut);
  const uint32_t source = sourceOffset(sourceValue);
  if (source == 0 || sourceDataOut == nullptr) {
    cacheModuleFailure(*module);
    return undefined();
  }
  size_t actualBytes = sourceBytes;
  if (!options_.readModule(resolved, sourceDataOut, &actualBytes,
                           options_.moduleUserData) ||
      actualBytes > sourceBytes) {
    header(source)->kind = detail::BlockKind::Free;
    hasFreeBlocks_ = true;
    setError(ErrorCode{239}, nullptr, 0);
    cacheModuleFailure(*module);
    return undefined();
  }
  setTextLength(sourceValue, actualBytes);
  module->source = source;
  header(source)->reserved = 1;
  importedSourceBytes_ += static_cast<uint32_t>(actualBytes);
  // The importing expression is still being evaluated.
  const uint8_t savedCollectDepth = collectDepth_;
  collectDepth_ = kNeverCollect;
  const Value exports = executeModule(*module);
  collectDepth_ = savedCollectDepth;
  return exports;
}

inline Value Runtime::get(const char *name) const {
  if (name == nullptr) {
    return undefined();
  }
  NameRef ref{name, static_cast<uint16_t>(std::strlen(name)), entrySource_};
  const int binding = findBinding(ref);
  if (binding < 0)
    return builtinGlobal(ref);
  const Value value = bindingValue(static_cast<size_t>(binding));
  return detail::isInternal(value) ? undefined() : value;
}

inline bool Runtime::set(const char *path, Value value, bool constant) {
  if (path == nullptr || path[0] == '\0') {
    setError(ErrorCode{15}, nullptr, 0);
    return false;
  }
  const char *dot = std::strchr(path, '.');
  const size_t firstLength = dot != nullptr ? static_cast<size_t>(dot - path)
                                            : std::strlen(path);
  if (firstLength == 0 || firstLength > UINT16_MAX) {
    setError(ErrorCode{16}, nullptr, 0);
    return false;
  }
  NameRef first{path, static_cast<uint16_t>(firstLength), 0};
  int binding = findBinding(first);
  if (dot == nullptr) {
    if (binding >= 0) {
      if (bindings_[binding].constant != 0) {
        setError(ErrorCode{17}, nullptr, 0);
        return false;
      }
      bindings_[binding].value = share(value);
      bindings_[binding].constant = constant ? 1U : 0U;
      return true;
    }
    Value nameValue = makeString(path, firstLength);
    if (error_.message[0] != '\0') {
      return false;
    }
    const StringView storedName = stringView(nameValue);
    return defineBinding(
        NameRef{storedName.data, static_cast<uint16_t>(storedName.size),
                static_cast<uint32_t>(detail::payloadOf(nameValue))},
        value, constant);
  }

  Value current;
  if (binding < 0) {
    current = makeObject();
    if (error_.message[0] != '\0') {
      return false;
    }
    Value nameValue = makeString(path, firstLength);
    if (error_.message[0] != '\0') {
      return false;
    }
    const StringView storedName = stringView(nameValue);
    if (!defineBinding(
            NameRef{storedName.data, static_cast<uint16_t>(storedName.size),
                    static_cast<uint32_t>(detail::payloadOf(nameValue))},
            current, true)) {
      return false;
    }
  } else {
    current = bindings_[binding].value;
  }

  const char *segment = dot + 1;
  while (true) {
    const char *nextDot = std::strchr(segment, '.');
    const size_t segmentLength =
        nextDot != nullptr ? static_cast<size_t>(nextDot - segment)
                           : std::strlen(segment);
    if (segmentLength == 0) {
      setError(ErrorCode{16}, nullptr, 0);
      return false;
    }
    if (nextDot == nullptr) {
      return objectSet(current, segment, segmentLength, value);
    }
    Value next = objectGet(current, segment, segmentLength);
    if (isUndefined(next)) {
      next = makeObject();
      if (!objectSet(current, segment, segmentLength, next)) {
        return false;
      }
    }
    if (detail::tagOf(next) != detail::Tag::Object) {
      setError(ErrorCode{18}, nullptr, 0);
      return false;
    }
    current = next;
    segment = nextDot + 1;
  }
}

inline bool Runtime::bind(const char *path, NativeFunction function,
                          void *userData) {
  if (function == nullptr || nativeCount_ >= options_.maxNatives) {
    setError(ErrorCode{19}, nullptr, 0);
    return false;
  }
  const uint16_t index = nativeCount_++;
  natives_[index].callback.function = function;
  natives_[index].userData = userData;
  if (!set(path, detail::boxed(detail::Tag::Native, index), true)) {
    nativeCount_--;
    return false;
  }
  return true;
}

inline bool Runtime::bindMethod(const char *path,
                                NativeMethodFunction function,
                                void *userData) {
  if (function == nullptr || nativeCount_ >= options_.maxNatives) {
    setError(ErrorCode{19}, nullptr, 0);
    return false;
  }
  const uint16_t index = nativeCount_++;
  natives_[index].callback.method = function;
  natives_[index].userData = userData;
  if (!set(path, detail::boxed(detail::Tag::NativeMethod, index), true)) {
    nativeCount_--;
    return false;
  }
  return true;
}

inline Value Runtime::builtinProperty(detail::BuiltinObject object,
                                      const char *key,
                                      size_t keyLength) {
  auto is = [key, keyLength](const char *name) {
    const size_t length = std::strlen(name);
    return length == keyLength && std::memcmp(key, name, length) == 0;
  };
  auto find = [key, keyLength](const char *names, detail::BuiltinFunction first) {
    return detail::findBuiltin(names, first, key, keyLength);
  };
  using B = detail::BuiltinFunction;
  using O = detail::BuiltinObject;
  switch (object) {
  case O::Math:
    if (is("PI"))
      return number(3.14159265358979323846);
    if (is("E"))
      return number(2.71828182845904523536);
    return find("abs floor ceil round min max pow sqrt trunc sin cos tan log "
                "exp atan2 random log10 asin",
                B::MathAbs);
  case O::Json:
    return find("parse stringify", B::JsonParse);
  case O::Date:
    return find("now parse UTC toISOString", B::DateNow);
  case O::Array:
    return find("isArray from", B::ArrayIsArray);
  case O::Object: {
    const Value found = find("keys values entries assign hasOwn fromEntries "
                             "defineProperty",
                             B::ObjectKeys);
    return !isUndefined(found)
               ? found
               : find("create getPrototypeOf setPrototypeOf "
                      "getOwnPropertyNames getOwnPropertySymbols "
                      "defineProperties getOwnPropertyDescriptor "
                      "isExtensible getOwnPropertyDescriptors freeze is",
                      B::ObjectCreate);
  }
  case O::String:
    return find("fromCharCode raw", B::StringFromCharCode);
  case O::Number: {
    if (is("MAX_SAFE_INTEGER"))
      return number(9007199254740991.0);
    if (is("MIN_SAFE_INTEGER"))
      return number(-9007199254740991.0);
    if (is("EPSILON"))
      return number(2.22044604925031308085e-16);
    const Value found = find("isFinite isNaN isInteger", B::NumberIsFinite);
    return !isUndefined(found) ? found
                               : find("parseInt parseFloat", B::ParseInt);
  }
  case O::Proxy:
    return find("revocable", B::ProxyRevocable);
  case O::Reflect: {
    Value found = find("get set has deleteProperty ownKeys apply construct "
                       "defineProperty",
                       B::ReflectGet);
    if (isUndefined(found))
      found = find("getPrototypeOf setPrototypeOf", B::ObjectGetPrototypeOf);
    return !isUndefined(found) ? found
                               : find("getOwnPropertyDescriptor isExtensible",
                                      B::ObjectGetOwnPropertyDescriptor);
  }
  case O::Symbol: {
    if (isUndefined(find("iterator asyncIterator hasInstance toPrimitive "
                         "toStringTag unscopables species",
                         B::Require)))
      return find("for", B::SymbolFor);
    char text[16] = "\xFF";
    std::memcpy(text + 1, key, keyLength);
    return detail::boxed(detail::Tag::String, internKey(text, keyLength + 1U));
  }
  case O::Promise:
    return find("resolve reject all race allSettled any", B::PromiseResolve);
  case O::Process:
    if (is("env"))
      return processEnvironment();
    if (is("argv"))
      return processArguments();
    if (is("pid"))
      return number(1);
    return find("cwd nextTick", B::ProcessCwd);
  default:
    if (object < O::Uint8Array || object == O::ArrayBuffer)
      return undefined();
    if (is("BYTES_PER_ELEMENT"))
      return number(1U << detail::elementShift(object));
    return find("from of", B::TypedArrayFrom);
  }
}

inline Value Runtime::readProperty(uint32_t property, Value receiver) {
  const Value value = propertyPayload(property)->value;
  if (detail::tagOf(value) != detail::Tag::Accessor)
    return value;
  const Value getter =
      static_cast<const detail::AccessorPayload *>(payload(offsetOf(value)))
          ->getter;
  // Outside of a script there is no step budget to run a getter with.
  return running_ && isCallable(getter)
             ? callValue(getter, receiver, nullptr, 0)
             : undefined();
}

// Default methods of a built-in type, which every value of it has.
inline Value Runtime::builtinMethod(detail::BuiltinObject type, const char *key,
                                    size_t keyLength) const {
  using B = detail::BuiltinFunction;
  using O = detail::BuiltinObject;
  Value found = undefined();
  auto find = [&found, key, keyLength](const char *names, B first) {
    if (detail::tagOf(found) == detail::Tag::Undefined)
      found = detail::findBuiltin(names, first, key, keyLength);
  };
  switch (type) {
  case O::Object:
    find("hasOwnProperty isPrototypeOf propertyIsEnumerable toString valueOf",
         B::ObjectHasOwnProperty);
    break;
  case O::Function:
    find("call apply bind toString", B::FunctionCall);
    break;
  case O::Error:
    find("toString", B::ErrorToString);
    break;
  case O::Boolean:
    find("toString", B::ValueToString);
    break;
  case O::Array:
    find("push pop shift unshift slice indexOf includes join concat forEach "
         "map filter reduce find some every reverse sort splice at entries "
         "keys values findIndex lastIndexOf fill flat flatMap",
         B::ArrayPush);
    find("toString", B::ArrayJoin);
    break;
  case O::Set:
    find("add has delete clear values forEach entries", B::SetAdd);
    find("keys", B::SetValues);
    break;
  case O::Map:
    find("get set has delete clear keys values entries forEach add",
         B::MapGet);
    break;
  case O::String:
    find("charAt charCodeAt slice substring substr includes indexOf startsWith "
         "endsWith trim toUpperCase toLowerCase split at replace replaceAll "
         "repeat padStart padEnd trimStart trimEnd lastIndexOf concat "
         "localeCompare match matchAll search",
         B::StringCharAt);
    find("toString", B::ObjectValueOf);
    find("valueOf", B::ObjectValueOf);
    break;
  case O::RegExp:
    find("test exec", B::RegExpTest);
    break;
  case O::Number:
    find("toString toFixed valueOf", B::NumberToString);
    break;
  case O::Promise:
    find("then catch finally", B::PromiseThen);
    break;
  case O::Date:
    find("getTime toISOString getFullYear getMonth getDate getDay getHours "
         "getMinutes getSeconds getMilliseconds",
         B::DateGetTime);
    find("valueOf toJSON getUTCFullYear getUTCMonth getUTCDate getUTCDay "
         "getUTCHours getUTCMinutes getUTCSeconds getUTCMilliseconds",
         B::DateGetTime);
    break;
  case O::ArrayBuffer:
    find("slice", B::TypedArraySlice);
    break;
  default:
    if (type >= O::Uint8Array)
      find("set slice subarray fill", B::TypedArraySet);
    break;
  }
  return found;
}

// Properties that a type computes itself.
inline bool Runtime::intrinsicProperty(Value receiver, const char *key,
                                       size_t keyLength, Value *result) {
  auto is = [key, keyLength](const char *name) {
    const size_t length = std::strlen(name);
    return length == keyLength && std::memcmp(key, name, length) == 0;
  };
  using O = detail::BuiltinObject;
  size_t count = 0;
  switch (detail::tagOf(receiver)) {
  case detail::Tag::Array:
    if (!is("length"))
      return false;
    count = arrayLength(receiver);
    break;
  case detail::Tag::String:
    if (!is("length"))
      return false;
    count = stringView(receiver).size;
    break;
  case detail::Tag::TypedArray: {
    if (is("length") && elementType(receiver) != O::ArrayBuffer) {
      count = typedArrayLength(receiver);
      break;
    }
    count = size_t(typedArrayPayload(receiver)->length)
            << detail::elementShift(elementType(receiver));
    if (is("byteLength"))
      break;
    if (elementType(receiver) == O::ArrayBuffer)
      return false;
    uint32_t owner = offsetOf(receiver);
    count = 0;
    if ((header(owner)->reserved & detail::kArrayView) != 0) {
      const auto *view =
          static_cast<const detail::TypedArrayView *>(payload(owner));
      owner = view->owner;
      count = view->begin;
    }
    if (is("byteOffset"))
      break;
    if (!is("buffer"))
      return false;
    *result = detail::boxed(detail::Tag::TypedArray, owner);
    if (elementType(*result) != O::ArrayBuffer)
      *result = makeArrayView(O::ArrayBuffer, *result, 0,
                              size_t(typedArrayPayload(*result)->length)
                                  << detail::elementShift(elementType(*result)));
    return true;
  }
  case detail::Tag::Set:
    if (!is("size"))
      return false;
    count = arrayLength(receiver);
    break;
  case detail::Tag::Map:
    if (!is("size"))
      return false;
    count = objectPropertyCount(receiver);
    break;
  case detail::Tag::BuiltinObject: {
    const auto type =
        static_cast<detail::BuiltinObject>(detail::payloadOf(receiver));
    *result = builtinProperty(type, key, keyLength);
    if (!isUndefined(*result))
      return true;
    if (is("name")) {
      *result = makeString(detail::builtinName(type));
    } else if (is("prototype")) {
      const uint32_t prototype = functionPrototype(receiver);
      if (prototype != 0)
        *result = detail::boxed(detail::Tag::Object, prototype);
    } else {
      return false;
    }
    return true;
  }
  case detail::Tag::Function: {
    const detail::FunctionPayload *function = functionPayload(receiver);
    if (function == nullptr)
      return false;
    if (is("prototype")) {
      const uint32_t prototype = functionPrototype(receiver);
      *result = prototype != 0 ? detail::boxed(detail::Tag::Object, prototype)
                               : undefined();
      return true;
    }
    const bool name = is("name");
    if ((!name && !is("length")) ||
        (function->extra != 0 &&
         findInherited(function->extra, key, keyLength) != 0))
      return false; // A static member of that name comes first.
    if (name)
      *result = makeString(function->name.length > 0
                               ? sourceData(function->source) +
                                     function->name.start
                               : nullptr,
                           function->name.length);
    else
      *result = number(function->parameterCount);
    return true;
  }
  default:
    return false;
  }
  *result = number(static_cast<double>(count));
  return true;
}

// Looks a property up among a value's fields, their prototypes and finally
// what the built-in type offers.
inline Value Runtime::fieldProperty(uint32_t fields, Value receiver,
                                    detail::BuiltinObject type, const char *key,
                                    size_t keyLength) {
  if (fields != 0) {
    uint32_t end = 0;
    const uint32_t found = findInherited(fields, key, keyLength, &end);
    if (found != 0)
      return readProperty(found, receiver);
    const uint16_t flags = header(end)->reserved;
    if ((flags & (detail::kNoPrototype | detail::kProxy)) != 0)
      return (flags & detail::kProxy) != 0
                 ? proxyGet(end, receiver, key, keyLength)
                 : undefined();
    if (builtinType(end) != detail::BuiltinObject::Object)
      type = builtinType(end);
  }
  return typeProperty(type, receiver, key, keyLength);
}

inline Value Runtime::typeProperty(detail::BuiltinObject type, Value receiver,
                                   const char *key, size_t keyLength) {
  using O = detail::BuiltinObject;
  if (const detail::ErrorPayload *data = errorPayload(receiver)) {
    if (keyLength == 7 && std::memcmp(key, "message", 7) == 0)
      return data->message;
    if (keyLength == 4 && std::memcmp(key, "name", 4) == 0)
      return data->name;
  }
  for (O at = type;; at = O::Object) {
    const uint32_t extended = prototypes_[static_cast<size_t>(
        at > O::Uint8Array ? O::Uint8Array : at)];
    const uint32_t found =
        extended != 0 ? findOwn(extended, key, keyLength) : 0;
    if (found != 0)
      return readProperty(found, receiver);
    const Value method = builtinMethod(at, key, keyLength);
    if (!isUndefined(method))
      return method;
    if (at == O::Object)
      break;
  }
  const detail::Tag tag = detail::tagOf(receiver);
  size_t length = 0;
  if (keyLength == 4 && tag == detail::Tag::Array &&
      header(offsetOf(receiver))->reserved == detail::kIterator &&
      std::memcmp(key, "next", 4) == 0)
    return detail::boxed(
        detail::Tag::BuiltinFunction,
        static_cast<uint16_t>(detail::BuiltinFunction::ArrayNext));
  if (keyLength == 9 && std::memcmp(key, "\xFFiterator", 9) == 0 &&
      (tag == detail::Tag::Map || sequenceLength(receiver, &length)))
    return detail::boxed(detail::Tag::BuiltinFunction,
                         static_cast<uint16_t>(
                             tag == detail::Tag::Map
                                 ? detail::BuiltinFunction::MapEntries
                                 : detail::BuiltinFunction::ArrayValues));
  if (keyLength == 11 && std::memcmp(key, "constructor", 11) == 0)
    return detail::boxed(detail::Tag::BuiltinObject,
                         static_cast<uint8_t>(type));
  return undefined();
}

inline Value Runtime::getProperty(Value receiver, const char *key,
                                  size_t keyLength) {
  const detail::Tag tag = detail::tagOf(receiver);
  if (tag == detail::Tag::Object)
    return fieldProperty(offsetOf(receiver), receiver,
                         detail::BuiltinObject::Object, key, keyLength);
  if (tag == detail::Tag::Null || tag == detail::Tag::Undefined) {
    setError(detail::ErrorKind::TypeError, ErrorCode{224}, nullptr, 0);
    return undefined();
  }
  if (tag == detail::Tag::Super) {
    const uint32_t home = offsetOf(receiver);
    const uint32_t parent = objectPayload(home)->parent;
    return fieldProperty(parent, thisValue_, builtinType(home), key, keyLength);
  }
  Value result;
  if (intrinsicProperty(receiver, key, keyLength, &result))
    return result;
  return fieldProperty(fieldsOf(receiver), receiver, builtinType(receiver), key,
                       keyLength);
}

inline uint32_t Runtime::findMarked(uint32_t object, const char *key,
                                    size_t keyLength, uint16_t mark,
                                    uint32_t *lastProperty) const {
  if (mark <= 1)
    return findOwn(object, key, keyLength, lastProperty);
  for (uint32_t at = objectPayload(object)->firstProperty; at != 0;
       at = propertyPayload(at)->next) {
    if (header(at)->reserved == mark &&
        keyMatches(*propertyPayload(at), key, keyLength))
      return at;
    if (lastProperty != nullptr)
      *lastProperty = at;
  }
  return 0;
}

inline bool Runtime::defineHidden(uint32_t object, const char *key,
                                  size_t keyLength, Value value,
                                  uint16_t mark) {
  uint32_t last = 0;
  uint32_t property = findMarked(object, key, keyLength, mark, &last);
  if (property != 0)
    propertyPayload(property)->value = share(value);
  else
    property = appendProperty(object, last, internKey(key, keyLength), value);
  if (property != 0)
    header(property)->reserved = mark;
  return property != 0;
}

// Private names belong to the class whose code is running.
inline uint32_t Runtime::findPrivate(Value receiver, NameRef name) {
  const detail::FunctionPayload *active =
      callDepth_ != 0 ? functionPayload(detail::boxed(detail::Tag::Function,
                                                      activeFunction_))
                      : nullptr;
  if (active != nullptr && (active->flags & detail::kHasSuper) != 0 &&
      active->home != 0) {
    const uint16_t mark = privateMark(active->home);
    for (uint32_t at = mark > 1 ? fieldsOf(receiver) : 0; at != 0;
         at = objectPayload(at)->parent) {
      const uint32_t found =
          findMarked(at, name.data, name.length, mark, nullptr);
      if (found != 0)
        return found;
    }
  }
  setError(detail::ErrorKind::TypeError, ErrorCode{255}, nullptr, 0);
  return 0;
}

inline Value Runtime::getPrivate(Value receiver, NameRef name) {
  const uint32_t property = findPrivate(receiver, name);
  return property != 0 ? readProperty(property, receiver) : undefined();
}

inline bool Runtime::setPrivate(Value receiver, NameRef name, Value value) {
  const uint32_t property = findPrivate(receiver, name);
  return property != 0 && writeValue(property, receiver, value);
}

// Undefined leaves the other half of an existing accessor as it is.
inline bool Runtime::defineAccessor(uint32_t object, const char *key,
                                    size_t keyLength, Value getter,
                                    Value setter, uint16_t mark) {
  uint32_t last = 0;
  uint32_t property = findMarked(object, key, keyLength, mark, &last);
  Value accessor =
      property != 0 ? propertyPayload(property)->value : undefined();
  if (detail::tagOf(accessor) != detail::Tag::Accessor) {
    const uint32_t offset = allocateBlock(detail::BlockKind::Accessor,
                                          sizeof(detail::AccessorPayload));
    if (offset == 0)
      return false;
    accessor = detail::boxed(detail::Tag::Accessor, offset);
    auto *data = static_cast<detail::AccessorPayload *>(payload(offset));
    data->getter = data->setter = undefined();
  }
  auto *data =
      static_cast<detail::AccessorPayload *>(payload(offsetOf(accessor)));
  if (!isUndefined(getter))
    data->getter = share(getter);
  if (!isUndefined(setter))
    data->setter = share(setter);
  hasAccessors_ = true;
  if (property != 0)
    propertyPayload(property)->value = accessor;
  else
    property =
        appendProperty(object, last, internKey(key, keyLength), accessor);
  if (property != 0)
    header(property)->reserved = mark;
  return property != 0;
}

inline bool Runtime::defineProperty(Value target, Value key,
                                    Value descriptor) {
  if (isProxy(target)) {
    const Value args[2] = {toStringValue(key), descriptor};
    Value result;
    return trap(offsetOf(target), "defineProperty", args, 2, &result)
               ? isTruthy(result)
               : defineProperty(
                     blockValue(proxyPayload(offsetOf(target)).target), args[0],
                     descriptor);
  }
  const uint32_t fields = isObjectLike(target) ? requireFields(target) : 0;
  if (fields == 0 || detail::tagOf(descriptor) != detail::Tag::Object) {
    if (error_.message[0] == '\0')
      setError(detail::ErrorKind::TypeError, ErrorCode{231}, nullptr, 0);
    return false;
  }
  const Value keyText = toStringValue(key);
  if (error_.message[0] != '\0')
    return false;
  const StringView name = stringView(keyText);
  const Value getter = getProperty(descriptor, "get", 3);
  const Value setter = getProperty(descriptor, "set", 3);
  const Value enumerable = getProperty(descriptor, "enumerable", 10);
  const uint32_t existing = findOwn(fields, name.data, name.size);
  const bool hidden = isSymbol(name) ||
                      (isUndefined(enumerable) && existing != 0
                           ? header(existing)->reserved != 0
                           : !isTruthy(enumerable));
  if (!isUndefined(getter) || !isUndefined(setter))
    return defineAccessor(fields, name.data, name.size, getter, setter, hidden);
  const bool given =
      findInherited(offsetOf(descriptor), "value", 5) != 0;
  if (!given && detail::tagOf(target) == detail::Tag::Function &&
      name.size == 9 && std::memcmp(name.data, "prototype", 9) == 0)
    return true; // Only changes flags, which are not kept.
  if (given || existing == 0) {
    const Value value = getProperty(descriptor, "value", 5);
    if (detail::tagOf(target) == detail::Tag::Array ||
        (detail::tagOf(target) == detail::Tag::Function && name.size == 9 &&
         std::memcmp(name.data, "prototype", 9) == 0))
      return setProperty(target, name.data, name.size, value);
    if (!defineHidden(fields, name.data, name.size, value))
      return false;
  }
  header(findOwn(fields, name.data, name.size))->reserved = hidden ? 1U : 0U;
  return true;
}

// Assigns to an existing property, or calls its setter.
inline bool Runtime::writeValue(uint32_t property, Value receiver,
                                Value value) {
  Value &slot = propertyPayload(property)->value;
  if (detail::tagOf(slot) != detail::Tag::Accessor) {
    slot = share(value);
    return true;
  }
  const Value setter =
      static_cast<const detail::AccessorPayload *>(payload(offsetOf(slot)))
          ->setter;
  if (isCallable(setter))
    callValue(setter, receiver, &value, 1);
  else
    setError(detail::ErrorKind::TypeError, ErrorCode{20}, nullptr, 0);
  return error_.message[0] == '\0';
}

inline bool Runtime::writeProperty(uint32_t object, Value receiver,
                                   const char *key, size_t keyLength,
                                   Value value) {
  uint32_t last = 0;
  uint32_t property = findOwn(object, key, keyLength, &last);
  if (property != 0)
    return writeValue(property, receiver, value);
  // Inherited setters and proxies take a write; without any there are none.
  if (hasAccessors_) {
    uint32_t end = object;
    property = findInherited(object, key, keyLength, &end);
    if ((header(end)->reserved & detail::kProxy) != 0)
      return proxySet(end, receiver, key, keyLength, value);
  }
  if (property != 0 && detail::tagOf(propertyPayload(property)->value) ==
                           detail::Tag::Accessor)
    return writeValue(property, receiver, value);
  return appendProperty(object, last, internKey(key, keyLength), value) != 0;
}

inline bool Runtime::setProperty(Value receiver, const char *key,
                                 size_t keyLength, Value value) {
  if (detail::tagOf(receiver) == detail::Tag::Object)
    return writeProperty(offsetOf(receiver), receiver, key, keyLength, value);
  if (detail::tagOf(receiver) == detail::Tag::Array && keyLength == 6 &&
      std::memcmp(key, "length", 6) == 0) {
    const double length = isNumber(value) ? toNumber(value) : -1;
    if (!(length >= 0 && length < UINT32_MAX) || std::floor(length) != length) {
      setError(detail::ErrorKind::RangeError, ErrorCode{89}, nullptr, 0);
      return false;
    }
    const size_t wanted = static_cast<size_t>(length);
    if (wanted > arrayLength(receiver))
      return arraySet(receiver, wanted - 1U, undefined());
    if (detail::ValuesPayload *values =
            valuesPayload(collection(receiver)->values))
      values->length = static_cast<uint32_t>(wanted);
    return true;
  }
  if (detail::tagOf(receiver) == detail::Tag::Super)
    return setProperty(thisValue_, key, keyLength, value);
  if (detail::FunctionPayload *function = functionPayload(receiver)) {
    if (keyLength == 9 && std::memcmp(key, "prototype", 9) == 0) {
      if ((function->flags & detail::kHasSuper) != 0)
        return true; // Classes keep theirs, and the others have none.
      const uint32_t prototype =
          isObjectLike(value) ? requireFields(value) : 0;
      function->home = prototype;
      if (prototype != 0)
        header(prototype)->reserved |= detail::kIsPrototype;
      return error_.message[0] == '\0';
    }
  }
  if (extraSlot(receiver) != nullptr) {
    if (keyLength == 7 && std::memcmp(key, "message", 7) == 0 &&
        detail::tagOf(receiver) == detail::Tag::Error) {
      static_cast<detail::ErrorPayload *>(payload(offsetOf(receiver)))
          ->message = share(value);
      return true;
    }
    const uint32_t fields = requireFields(receiver);
    return fields != 0 &&
           writeProperty(fields, receiver, key, keyLength, value);
  }
  setError(detail::ErrorKind::TypeError, ErrorCode{20}, nullptr, 0);
  return false;
}

inline bool Runtime::resolveIndex(Value receiver, Value key, NameRef *name,
                                  int64_t *index, bool *numeric) {
  *numeric = false;
  *index = 0;
  *name = NameRef{};
  if (isNumber(key)) {
    const double raw = toNumber(key);
    const double maximumIndex =
        sizeof(size_t) < sizeof(int64_t) ? static_cast<double>(SIZE_MAX)
                                         : static_cast<double>(INT64_MAX);
    if (std::isfinite(raw) && raw >= 0 && std::floor(raw) == raw &&
        raw <= maximumIndex) {
      *numeric = true;
      *index = static_cast<int64_t>(raw);
      size_t length = 0;
      if (sequenceLength(receiver, &length))
        return true;
    }
  }
  Value keyText = toStringValue(key);
  const StringView text = stringView(keyText);
  if (text.size > UINT16_MAX) {
    setError(ErrorCode{21}, nullptr, 0);
    return false;
  }
  *name = NameRef{text.data, static_cast<uint16_t>(text.size),
                  static_cast<uint32_t>(detail::payloadOf(keyText))};
  if (!*numeric && detail::tagOf(receiver) != detail::Tag::Object) {
    hasElement(receiver, text, numeric); // "0", as in `for...in`
    if (*numeric)
      *index = static_cast<int64_t>(std::strtoul(text.data, nullptr, 10));
  }
  return error_.message[0] == '\0';
}

inline Value Runtime::readIndex(Value receiver, NameRef name, int64_t index,
                                bool numeric) {
  size_t length = 0;
  if (numeric && sequenceLength(receiver, &length))
    return sequenceAt(receiver, static_cast<size_t>(index));
  return getProperty(receiver, name.data, name.length);
}

inline bool Runtime::setIndex(Value receiver, NameRef name, int64_t index,
                              bool numeric, Value value) {
  if (numeric && detail::tagOf(receiver) == detail::Tag::Array) {
    return index >= 0 && arraySet(receiver, static_cast<size_t>(index), value);
  }
  if (numeric && detail::tagOf(receiver) == detail::Tag::Set) {
    setError(ErrorCode{22}, nullptr, 0);
    return false;
  }
  if (numeric && detail::tagOf(receiver) == detail::Tag::TypedArray)
    return index >= 0 &&
           typedArraySet(receiver, static_cast<size_t>(index), value);
  if (name.data == nullptr) {
    setError(ErrorCode{23}, nullptr, 0);
    return false;
  }
  return setProperty(receiver, name.data, name.length, value);
}

inline bool Runtime::deleteIndex(Value receiver, NameRef name, int64_t index,
                                 bool numeric) {
  if (numeric && detail::tagOf(receiver) == detail::Tag::Array) {
    detail::CollectionPayload *owner = collection(receiver);
    detail::ValuesPayload *values =
        owner != nullptr ? valuesPayload(owner->values) : nullptr;
    if (index >= 0 && values != nullptr &&
        static_cast<size_t>(index) < values->length) {
      valuesData(values)[static_cast<size_t>(index)] = undefined();
    }
    return true;
  }
  if (numeric && detail::tagOf(receiver) == detail::Tag::TypedArray)
    return false;
  if (name.data == nullptr || !isObjectLike(receiver))
    return false;
  const uint32_t fields = fieldsOf(receiver);
  if (isProxy(receiver)) {
    const Value key =
        detail::boxed(detail::Tag::String, internKey(name.data, name.length));
    Value result;
    return trap(fields, "deleteProperty", &key, 1, &result)
               ? isTruthy(result)
               : deleteFrom(blockValue(proxyPayload(fields).target), key);
  }
  return fields == 0 ||
         deleteProperty(detail::boxed(detail::Tag::Object, fields), name.data,
                        name.length);
}

// Whether an array-like value has an element or length under a key. Clears
// numeric for other keys, which may still name a field.
inline bool Runtime::hasElement(Value value, StringView key,
                                bool *numeric) const {
  const detail::Tag tag = detail::tagOf(value);
  *numeric = false;
  if (tag != detail::Tag::Array && tag != detail::Tag::String &&
      tag != detail::Tag::TypedArray)
    return false;
  if (key.size == 6 && std::memcmp(key.data, "length", 6) == 0)
    return true;
  uint64_t index = 0;
  for (size_t i = 0; i < key.size; i++) {
    if (key.data[i] < '0' || key.data[i] > '9')
      return false;
    index = index * 10U + static_cast<uint64_t>(key.data[i] - '0');
    if (index > UINT32_MAX)
      return false;
  }
  *numeric = key.size > 0;
  size_t length = 0;
  sequenceLength(value, &length);
  return *numeric && index < length;
}

inline bool Runtime::hasOwn(Value value, StringView key) const {
  bool numeric = false;
  if (hasElement(value, key, &numeric))
    return true;
  auto is = [key](const char *name) {
    const size_t length = std::strlen(name);
    return length == key.size && std::memcmp(key.data, name, length) == 0;
  };
  if (detail::tagOf(value) == detail::Tag::Error && is("message"))
    return true;
  if (detail::tagOf(value) == detail::Tag::Function &&
      (is("prototype") || is("name") || is("length")))
    return true;
  const uint32_t fields = fieldsOf(value);
  if (fields == 0)
    return false;
  if (findOwn(fields, key.data, key.size) != 0)
    return true;
  // The members of a built-in prototype are not stored in it.
  const detail::BuiltinObject type = builtinType(fields);
  return fields == prototypes_[static_cast<size_t>(type)] &&
         (is("constructor") ||
          !isUndefined(builtinMethod(type, key.data, key.size)));
}

inline bool Runtime::hasIndex(Value receiver, Value key) {
  if (!isObjectLike(receiver) && !isString(receiver)) {
    setError(detail::ErrorKind::TypeError, ErrorCode{229}, nullptr, 0);
    return false;
  }
  Value keyText = toStringValue(key);
  if (error_.message[0] != '\0')
    return false;
  const StringView text = stringView(keyText);
  bool numeric = false;
  if (hasElement(receiver, text, &numeric))
    return true;
  const uint32_t fields = fieldsOf(receiver);
  uint32_t end = 0;
  if (fields != 0 && findInherited(fields, text.data, text.size, &end) != 0)
    return true; // Found without running a getter.
  if (end != 0 && (header(end)->reserved & detail::kProxy) != 0) {
    Value result;
    return trap(end, "has", &keyText, 1, &result)
               ? isTruthy(result)
               : hasIndex(blockValue(proxyPayload(end).target), keyText);
  }
  return !numeric && !isUndefined(getProperty(receiver, text.data, text.size));
}

// Calls a trap with the target in front of the arguments. False if the handler
// has none, so that the operation goes to the target itself.
[[gnu::noinline]] inline bool Runtime::trap(uint32_t proxy, const char *name,
                                            const Value *args, size_t argc,
                                            Value *result) {
  *result = undefined();
  const detail::ProxyPayload &data = proxyPayload(proxy);
  if (data.handler == 0 || nativeStackExhausted()) {
    setError(data.handler == 0 ? detail::ErrorKind::TypeError
                               : detail::ErrorKind::Error,
             ErrorCode{data.handler == 0 ? uint8_t{231} : uint8_t{93}}, nullptr,
             0);
    return true;
  }
  const Value handler = blockValue(data.handler);
  const Value method = getProperty(handler, name, std::strlen(name));
  if (!isCallable(method))
    return error_.message[0] != '\0';
  Value all[4] = {blockValue(data.target)};
  for (size_t i = 0; i < argc; i++)
    all[i + 1U] = args[i];
  *result = callValue(method, handler, all, argc + 1U);
  return true;
}

inline Value Runtime::proxyGet(uint32_t proxy, Value receiver, const char *key,
                               size_t keyLength) {
  const Value args[2] = {
      detail::boxed(detail::Tag::String, internKey(key, keyLength)), receiver};
  Value result;
  return trap(proxy, "get", args, 2, &result)
             ? result
             : getFrom(blockValue(proxyPayload(proxy).target), args[0],
                       receiver);
}

inline bool Runtime::proxySet(uint32_t proxy, Value receiver, const char *key,
                              size_t keyLength, Value value) {
  const Value args[3] = {
      detail::boxed(detail::Tag::String, internKey(key, keyLength)), value,
      receiver};
  Value result;
  return trap(proxy, "set", args, 3, &result)
             ? error_.message[0] == '\0'
             : setFrom(blockValue(proxyPayload(proxy).target), args[0], value,
                       receiver);
}

inline Value Runtime::getFrom(Value object, Value key, Value receiver) {
  NameRef name;
  int64_t index = 0;
  bool numeric = false;
  if (!resolveIndex(object, key, &name, &index, &numeric))
    return undefined();
  return detail::tagOf(object) == detail::Tag::Object
             ? fieldProperty(offsetOf(object), receiver,
                             detail::BuiltinObject::Object, name.data,
                             name.length)
             : readIndex(object, name, index, numeric);
}

inline bool Runtime::setFrom(Value object, Value key, Value value,
                             Value receiver) {
  NameRef name;
  int64_t index = 0;
  bool numeric = false;
  if (!resolveIndex(object, key, &name, &index, &numeric))
    return false;
  if (detail::tagOf(object) != detail::Tag::Object)
    return setIndex(object, name, index, numeric, value);
  // Data goes to a receiver that merely inherits from the object.
  if (proxyTarget(receiver).bits != proxyTarget(object).bits &&
      isObjectLike(receiver) && !isProxy(object)) {
    const uint32_t found =
        findInherited(offsetOf(object), name.data, name.length);
    if (found == 0 || detail::tagOf(propertyPayload(found)->value) !=
                          detail::Tag::Accessor)
      return requireFields(receiver) != 0 &&
             defineHidden(fieldsOf(receiver), name.data, name.length, value, 0);
  }
  return writeProperty(offsetOf(object), receiver, name.data, name.length,
                       value);
}

inline bool Runtime::deleteFrom(Value object, Value key) {
  NameRef name;
  int64_t index = 0;
  bool numeric = false;
  return resolveIndex(object, key, &name, &index, &numeric) &&
         deleteIndex(object, name, index, numeric);
}

// Lists the own keys of any object, hidden ones included.
inline Value Runtime::ownKeys(Value object, bool names, bool symbols) {
  const Value result = makeArray();
  Value listed = undefined();
  if (isProxy(object)) {
    if (!trap(offsetOf(object), "ownKeys", nullptr, 0, &listed))
      listed = ownKeys(blockValue(proxyPayload(offsetOf(object)).target), true,
                       true);
    for (size_t i = 0; i < arrayLength(listed); i++)
      if (isSymbol(stringView(arrayAt(listed, i))) ? symbols : names)
        arrayPush(result, arrayAt(listed, i));
    return result;
  }
  size_t length = 0;
  if (names && detail::tagOf(object) != detail::Tag::Set &&
      sequenceLength(object, &length)) {
    for (size_t i = 0; i < length && error_.message[0] == '\0'; i++)
      arrayPush(result, toStringValue(number(static_cast<double>(i))));
    arrayPush(result, makeString("length"));
  }
  const uint32_t fields = fieldsOf(object);
  for (uint32_t at = fields != 0 ? objectPayload(fields)->firstProperty : 0;
       at != 0 && error_.message[0] == '\0'; at = propertyPayload(at)->next) {
    const Value name = keyValue(*propertyPayload(at));
    const StringView text = stringView(name);
    const bool internal = header(at)->reserved != 0 && text.size > 0 &&
                          (text.data[0] == ' ' || text.data[0] == '#');
    if (isString(name) && !internal && (isSymbol(text) ? symbols : names))
      arrayPush(result, name); // The rest are private or of a weak Map.
  }
  return result;
}

inline Runtime::Own Runtime::ownProperty(Value object, Value key) {
  if (isProxy(object)) {
    Value about;
    if (!trap(offsetOf(object), "getOwnPropertyDescriptor", &key, 1, &about))
      return ownProperty(blockValue(proxyPayload(offsetOf(object)).target),
                         key);
    return !isObjectLike(about) ? Own::None
           : isTruthy(getProperty(about, "enumerable", 10)) ? Own::Enumerable
                                                            : Own::Hidden;
  }
  const StringView name = stringView(key);
  if (!isObjectLike(object) || !hasOwn(object, name))
    return Own::None;
  bool visible = false;
  hasElement(object, name, &visible);
  const uint32_t fields = fieldsOf(object);
  const uint32_t found =
      fields != 0 ? findOwn(fields, name.data, name.size) : 0;
  return visible || (found != 0 && header(found)->reserved == 0)
             ? Own::Enumerable
             : Own::Hidden;
}

// A copy of what a proxy shows through its traps, for code that lists or reads
// everything. Other values are returned as they are.
inline Value Runtime::plain(Value value, bool values) {
  if (!isProxy(value))
    return value;
  const Value target = proxyTarget(value);
  if (detail::tagOf(target) == detail::Tag::Array) {
    const double length = toNumber(getProperty(value, "length", 6));
    const Value copy = makeArray();
    for (double i = 0; i < length && error_.message[0] == '\0'; i++)
      arrayPush(copy, getFrom(value, number(i), value));
    return copy;
  }
  if (detail::tagOf(target) != detail::Tag::Object)
    return target;
  const Value keys = ownKeys(value, true, false);
  const Value copy = makeObject();
  for (size_t i = 0; i < arrayLength(keys) && error_.message[0] == '\0'; i++) {
    const Value key = arrayAt(keys, i);
    if (ownProperty(value, key) != Own::Enumerable)
      continue;
    const StringView name = stringView(key);
    objectSet(copy, name.data, name.size,
              values ? getProperty(value, name.data, name.size) : undefined());
  }
  return copy;
}

// Array methods run on a copy. What they changed goes back through the traps.
[[gnu::noinline]] inline Value
Runtime::callOnProxy(detail::BuiltinFunction function, Value proxy,
                     const Value *args, size_t argc) {
  using B = detail::BuiltinFunction;
  if (function == B::ArrayPush) { // The most common one needs no copy.
    double length = toNumber(getProperty(proxy, "length", 6));
    for (size_t i = 0; i < argc && error_.message[0] == '\0'; i++)
      setFrom(proxy, number(length++), args[i], proxy);
    if (error_.message[0] == '\0')
      setProperty(proxy, "length", 6, number(length));
    return number(length);
  }
  const Value copy = plain(proxy);
  const bool writes = function <= B::ArrayUnshift ||
                      function == B::ArrayReverse || function == B::ArraySort ||
                      function == B::ArraySplice || function == B::ArrayFill;
  const Value old =
      writes ? callBuiltin(B::ArraySlice, copy, nullptr, 0) : undefined();
  if (error_.message[0] != '\0')
    return undefined();
  const Value result = callBuiltin(function, copy, args, argc);
  const size_t length = writes ? arrayLength(copy) : 0;
  for (size_t i = 0; i < length && error_.message[0] == '\0'; i++)
    if (i >= arrayLength(old) ||
        !strictEqual(arrayAt(old, i), arrayAt(copy, i)))
      setFrom(proxy, number(static_cast<double>(i)), arrayAt(copy, i), proxy);
  if (writes && length != arrayLength(old) && error_.message[0] == '\0')
    setProperty(proxy, "length", 6, number(static_cast<double>(length)));
  return result.bits == copy.bits ? proxy : result;
}

// Host functions cannot run traps, so they get what a proxy stands for.
[[gnu::noinline]] inline Value Runtime::callBare(Value function, Value receiver,
                                                 const Value *args,
                                                 size_t argc) {
  Value bare[kMaxArguments];
  for (size_t i = 0; i < argc; i++)
    bare[i] = proxyTarget(args[i]);
  return callHost(function, proxyTarget(receiver), bare, argc);
}

inline Value Runtime::makeFunction(
    uint32_t source, uint32_t bodyStart, uint32_t bodyEnd,
    const detail::ParameterSpan *parameters, size_t parameterCount,
    uint16_t flags, detail::ParameterSpan name, size_t captureCount,
    uint32_t home) {
  if (parameterCount > UINT8_MAX || captureCount > UINT16_MAX ||
      bodyEnd < bodyStart ||
      (!validOffset(source, detail::BlockKind::Source) &&
       (flags & detail::kBoundFunction) == 0)) {
    return fail(ErrorCode{24});
  }
  const uint32_t offset = allocateBlock(
      detail::BlockKind::Function,
      sizeof(detail::FunctionPayload) +
          parameterCount * sizeof(detail::ParameterSpan) +
          captureCount * sizeof(detail::Capture));
  if (offset == 0) {
    return undefined();
  }
  auto *function =
      static_cast<detail::FunctionPayload *>(payload(offset));
  function->source = source;
  function->bodyStart = bodyStart;
  function->bodyEnd = bodyEnd;
  function->flags = flags;
  function->parameterCount = static_cast<uint8_t>(parameterCount);
  function->name = name;
  function->name.reserved = static_cast<uint16_t>(captureCount);
  function->home = home;
  if (parameterCount > 0) {
    std::memcpy(functionParameters(function), parameters,
                parameterCount * sizeof(detail::ParameterSpan));
  }
  for (size_t i = 0; i < captureCount; i++)
    functionCaptures(function)[i].value = undefined();
  return detail::boxed(detail::Tag::Function, offset);
}

inline bool Runtime::strictEqual(Value left, Value right) const {
  const ValueType leftType = typeOf(left);
  const ValueType rightType = typeOf(right);
  if (leftType != rightType) {
    return false;
  }
  if (leftType == ValueType::Number) {
    const double a = detail::numberOf(left);
    const double b = detail::numberOf(right);
    return !std::isnan(a) && !std::isnan(b) && a == b;
  }
  if (leftType == ValueType::String) {
    const StringView a = stringView(left);
    const StringView b = stringView(right);
    return a.size == b.size &&
           (a.size == 0 || std::memcmp(a.data, b.data, a.size) == 0);
  }
  return left.bits == right.bits;
}

inline int Runtime::compare(Value left, Value right) const {
  if (isString(left) && isString(right)) {
    const StringView a = stringView(left);
    const StringView b = stringView(right);
    const size_t common = a.size < b.size ? a.size : b.size;
    const int compared = common > 0 ? std::memcmp(a.data, b.data, common) : 0;
    if (compared != 0) {
      return compared < 0 ? -1 : 1;
    }
    return a.size == b.size ? 0 : (a.size < b.size ? -1 : 1);
  }
  const double a = toNumber(left);
  const double b = toNumber(right);
  if (std::isnan(a) || std::isnan(b)) {
    return 0;
  }
  return a == b ? 0 : (a < b ? -1 : 1);
}

inline Value Runtime::concatenate(Value left, Value right) {
  Value a = toStringValue(left);
  Value b = toStringValue(right);
  if (error_.message[0] != '\0') {
    return undefined();
  }
  const StringView leftText = stringView(a);
  const StringView rightText = stringView(b);
  char *joined = nullptr;
  Value result = makeStringBuffer(leftText.size + rightText.size, &joined);
  if (joined != nullptr) {
    std::memcpy(joined, leftText.data, leftText.size);
    std::memcpy(joined + leftText.size, rightText.data, rightText.size);
  }
  return result;
}

inline bool Runtime::appendStringAssignment(Value left, Value right,
                                            Value *result) {
  if (result == nullptr || !isString(left)) {
    return false;
  }
  Value suffix = toStringValue(right);
  if (error_.message[0] != '\0') {
    *result = undefined();
    return true;
  }
  const StringView leftText = stringView(left);
  const StringView rightText = stringView(suffix);
  if (rightText.size > UINT32_MAX - leftText.size) {
    *result = fail(ErrorCode{6});
    return true;
  }
  const size_t length = leftText.size + rightText.size;
  const uint32_t leftOffset =
      static_cast<uint32_t>(detail::payloadOf(left));
  detail::BlockHeader *leftBlock = header(leftOffset);
  const size_t requiredSize = detail::align8(
      sizeof(detail::BlockHeader) + sizeof(uint32_t) + length + 1U);

  bool owned = leftBlock->reserved == 0;
  for (size_t i = 0; owned && i < temporaryRootCount_; i++)
    owned = temporaryRoots_[i].bits != left.bits; // Pinned by the evaluator.

  if (owned && requiredSize > leftBlock->size &&
      leftOffset + leftBlock->size == heapUsed_) {
    size_t grownSize = leftBlock->size;
    while (grownSize < requiredSize && grownSize <= UINT32_MAX / 2U)
      grownSize *= 2U;
    if (grownSize < requiredSize || grownSize > heapCapacity_ - leftOffset)
      grownSize = requiredSize;
    if (grownSize <= heapCapacity_ - leftOffset) {
      std::memset(heap_ + heapUsed_, 0,
                  grownSize - static_cast<size_t>(leftBlock->size));
      leftBlock->size = static_cast<uint32_t>(grownSize);
      heapUsed_ = leftOffset + leftBlock->size;
      // A cursor at the old end would now point into the text.
      for (uint32_t &cursor : allocationCursor_) {
        if (cursor > leftOffset)
          cursor = heapUsed_;
      }
      if (heapUsed_ > peakHeapUsed_)
        peakHeapUsed_ = heapUsed_;
    }
  }

  if (owned && requiredSize <= leftBlock->size) {
    char *characters = reinterpret_cast<char *>(
        static_cast<uint8_t *>(payload(leftOffset)) + sizeof(uint32_t));
    std::memmove(characters + leftText.size, rightText.data, rightText.size);
    const uint32_t storedLength = static_cast<uint32_t>(length);
    std::memcpy(payload(leftOffset), &storedLength, sizeof(storedLength));
    characters[length] = '\0';
    *result = left;
    return true;
  }

  size_t capacity = leftBlock->size - sizeof(detail::BlockHeader) -
                    sizeof(uint32_t) - 1U;
  if (capacity == 0)
    capacity = 8;
  while (capacity < length && capacity <= UINT32_MAX / 2U)
    capacity *= 2U;
  if (capacity < length)
    capacity = length;
  const uint32_t offset = allocateBlock(
      detail::BlockKind::String, sizeof(uint32_t) + capacity + 1U);
  if (offset == 0) {
    *result = undefined();
    return true;
  }
  uint8_t *blockData = static_cast<uint8_t *>(payload(offset));
  const uint32_t storedLength = static_cast<uint32_t>(length);
  std::memcpy(blockData, &storedLength, sizeof(storedLength));
  char *characters =
      reinterpret_cast<char *>(blockData + sizeof(uint32_t));
  std::memcpy(characters, leftText.data, leftText.size);
  std::memcpy(characters + leftText.size, rightText.data, rightText.size);
  characters[length] = '\0';
  *result = detail::boxed(detail::Tag::String, offset);
  return true;
}

inline bool Runtime::pushRoot(Value value) {
  if (temporaryRootCount_ >= options_.maxTemporaryRoots) {
    setError(ErrorCode{25}, nullptr, 0);
    return false;
  }
  temporaryRoots_[temporaryRootCount_++] = value;
  return true;
}

inline void Runtime::popRoots(uint16_t count) {
  temporaryRootCount_ = count <= temporaryRootCount_
                            ? static_cast<uint16_t>(temporaryRootCount_ - count)
                            : 0;
}

inline RootHandle Runtime::retain(Value value) {
  for (uint16_t i = 0; i < options_.maxHostRoots; i++) {
    if (hostRootUsed_[i] == 0) {
      hostRootUsed_[i] = 1;
      hostRoots_[i] = share(value);
      return i;
    }
  }
  setError(ErrorCode{26}, nullptr, 0);
  return kInvalidRoot;
}

inline void Runtime::release(RootHandle handle) {
  if (handle < options_.maxHostRoots) {
    hostRootUsed_[handle] = 0;
    hostRoots_[handle] = undefined();
  }
}

inline Value Runtime::retained(RootHandle handle) const {
  return handle < options_.maxHostRoots && hostRootUsed_[handle] != 0
             ? hostRoots_[handle]
             : undefined();
}

inline PromiseState Runtime::promiseState(Value promise) const {
  const detail::PromisePayload *data = promisePayload(promise);
  for (uint8_t depth = 0; data != nullptr && data->state == 3 && depth < 16;
       depth++) {
    data = promisePayload(data->result);
  }
  if (data == nullptr || data->state == 0 || data->state == 3) {
    return PromiseState::Pending;
  }
  return data->state == 1 ? PromiseState::Fulfilled : PromiseState::Rejected;
}

inline Value Runtime::promiseResult(Value promise) const {
  const detail::PromisePayload *data = promisePayload(promise);
  for (uint8_t depth = 0; data != nullptr && data->state == 3 && depth < 16;
       depth++) {
    data = promisePayload(data->result);
  }
  return data != nullptr && (data->state == 1 || data->state == 2)
             ? data->result
             : undefined();
}

inline bool Runtime::queuePromiseReaction(Value promise) {
  detail::PromisePayload *data = promisePayload(promise);
  if (data == nullptr) {
    setError(ErrorCode{5}, nullptr, 0);
    return false;
  }
  while (data->queued == 0) {
    const uint32_t more = data->nextJob; // Further reactions, if any
    const uint32_t offset = offsetOf(promise);
    data->nextJob = 0;
    data->queued = 1;
    if (promiseJobTail_ != 0)
      static_cast<detail::PromisePayload *>(payload(promiseJobTail_))->nextJob =
          offset;
    else
      promiseJobHead_ = offset;
    promiseJobTail_ = offset;
    if (more == 0)
      break;
    promise = detail::boxed(detail::Tag::Promise, more);
    detail::PromisePayload *reaction = promisePayload(promise);
    reaction->state = data->state;
    reaction->result = data->result;
    data = reaction;
  }
  return true;
}

inline bool Runtime::adoptPromise(Value promise, Value result, bool rejected) {
  detail::PromisePayload *data = promisePayload(promise);
  if (data == nullptr || data->state != 0) {
    return false;
  }
  if (!rejected && detail::tagOf(result) == detail::Tag::Promise) {
    if (result.bits == promise.bits) {
      data->state = 2;
      data->result = makeString("promise cannot resolve itself");
    } else {
      data->state = 3;
      data->result = result;
      hasAdoptedPromises_ = true;
    }
  } else {
    data->state = rejected ? 2U : 1U;
    data->result = share(result);
  }
  if (data->state != 3 && !isUndefined(data->child) &&
      !queuePromiseReaction(promise)) {
    return false;
  }
  return error_.message[0] == '\0';
}

inline bool Runtime::settlePromise(Value promise, Value result,
                                   bool rejected) {
  if (running_ && detail::tagOf(promise) != detail::Tag::Promise) {
    return false;
  }
  return adoptPromise(promise, result, rejected);
}

inline Value Runtime::promiseThen(Value promise, Value onFulfilled,
                                  Value onRejected, uint16_t job) {
  if (promisePayload(promise) == nullptr)
    return fail(ErrorCode{27});
  const Value child = makePromise();
  return addReaction(promise, onFulfilled, onRejected, child, job)
             ? child
             : undefined();
}

// Queues a reaction for when source settles, or right away for a value that is
// not a promise. A promise has room for one; the others get their own blocks.
inline bool Runtime::addReaction(Value source, Value onFulfilled,
                                 Value onRejected, Value child, uint16_t job) {
  detail::PromisePayload *data = promisePayload(source);
  if (data == nullptr || !isUndefined(data->child)) {
    const Value extra = makePromise();
    detail::PromisePayload *reaction = promisePayload(extra);
    if (reaction == nullptr)
      return false;
    if (data == nullptr) {
      reaction->state = 1;
      reaction->result = share(source);
    } else if (data->state == 1 || data->state == 2) {
      reaction->state = data->state;
      reaction->result = data->result;
    } else {
      while (data->nextJob != 0)
        data = static_cast<detail::PromisePayload *>(payload(data->nextJob));
      data->nextJob = offsetOf(extra);
    }
    source = extra;
    data = reaction;
  }
  data->onFulfilled = share(onFulfilled);
  data->onRejected = share(onRejected);
  data->child = child;
  data->job = job;
  return error_.message[0] == '\0' &&
         ((data->state != 1 && data->state != 2) ||
          queuePromiseReaction(source));
}

inline Value Runtime::combinePromises(Value items, uint16_t job) {
  size_t count = 0;
  items = listOf(items);
  if (!sequenceLength(items, &count))
    return rejectCurrentError();
  const Value combined = makePromise();
  const Value values = makeArray(count + 1U);
  arraySet(values, count, number(static_cast<double>(count)));
  if (error_.message[0] != '\0')
    return undefined();
  promisePayload(combined)->result = values;
  if (count == 0 && job != detail::kRaceJob) {
    arraySet(values, 0, number(1));
    settleCombined(combined, job, 0, undefined(), job == detail::kAnyJob);
  }
  for (size_t i = 0; i < count && error_.message[0] == '\0'; i++) {
    const Value index = number(static_cast<double>(i));
    addReaction(sequenceAt(items, i), index, index, combined, job);
  }
  return combined;
}

inline void Runtime::settleCombined(Value combined, uint16_t job, size_t index,
                                    Value item, bool rejected) {
  detail::PromisePayload *data = promisePayload(combined);
  if (data == nullptr || data->state != 0)
    return; // An earlier item has decided.
  if (job == detail::kRaceJob ||
      job == (rejected ? detail::kAllJob : detail::kAnyJob)) {
    adoptPromise(combined, item, rejected);
    return;
  }
  if (job == detail::kAllSettledJob) {
    const Value entry = makeObject();
    objectSet(entry, "status", makeString(rejected ? "rejected" : "fulfilled"));
    objectSet(entry, rejected ? "reason" : "value", item);
    item = entry;
  }
  Value values = data->result;
  const size_t count = arrayLength(values) - 1U;
  const double open = toNumber(arrayAt(values, count)) - 1;
  arraySet(values, index, item);
  arraySet(values, count, number(open));
  if (open > 0 || error_.message[0] != '\0')
    return;
  valuesPayload(collection(values)->values)->length =
      static_cast<uint32_t>(count);
  if (job == detail::kAnyJob) {
    const Value error = makeError(detail::ErrorKind::Error,
                                  makeString("All promises were rejected"));
    const Value name = makeString("AggregateError");
    if (error_.message[0] != '\0')
      return;
    static_cast<detail::ErrorPayload *>(payload(offsetOf(error)))->name =
        share(name);
    setProperty(error, "errors", 6, values);
    values = error;
  }
  adoptPromise(combined, values, job == detail::kAnyJob);
}

inline Value Runtime::awaitValue(Value value) {
  uint8_t adoptions = 0;
  while (detail::tagOf(value) == detail::Tag::Promise) {
    detail::PromisePayload *data = promisePayload(value);
    if (data == nullptr) {
      return fail(ErrorCode{31});
    }
    if (data->state == 3) {
      if (++adoptions > 16)
        return fail(ErrorCode{35});
      value = data->result;
    } else if (data->state == 2) {
      return raiseException(data->result);
    } else if (data->state == 1) {
      return data->result;
    } else if (hasPendingJobs()) {
      // An earlier .then() may settle this promise, so let its handler run.
      if (!step(nullptr, 0))
        return undefined();
      runJobs(1);
      if (error_.message[0] != '\0')
        return undefined();
    } else if (options_.awaitPending == nullptr) {
      return fail(ErrorCode{33});
    } else if (!options_.awaitPending(*this, value, options_.awaitUserData) ||
               (data->state == 0 && !hasPendingJobs())) {
      return fail(ErrorCode{32});
    }
  }
  return value;
}

inline Value Runtime::parseJsonPromise(Value text) {
  Value promise = makePromise();
  if (isUndefined(promise))
    return promise;
  if (!isString(text)) {
    adoptPromise(promise, makeString("JSON input must be a string"), true);
    return promise;
  }
  Value result = undefined();
  if (options_.jsonParse != nullptr) {
    result = options_.jsonParse(*this, stringView(text), options_.jsonUserData);
#if !defined(POCKETINKJS_DISABLE_BUILTIN_JSON_PARSER)
  } else {
    result = jsonParse(stringView(text));
#else
  } else {
    setError(ErrorCode{36}, nullptr, 0);
#endif
  }
  if (error_.message[0] != '\0') {
    char message[sizeof(error_.message)];
    std::snprintf(message, sizeof(message), "%s", error_.message);
    clearError();
    adoptPromise(promise, makeString(message), true);
  } else {
    adoptPromise(promise, result, false);
  }
  return promise;
}

inline void Runtime::refreshAdoptedPromises() {
  if (!hasAdoptedPromises_)
    return;
  hasAdoptedPromises_ = false;
  for (uint32_t offset = 8; offset < heapUsed_;
       offset += header(offset)->size) {
    if (header(offset)->kind != detail::BlockKind::Promise)
      continue;
    const Value promise = detail::boxed(detail::Tag::Promise, offset);
    detail::PromisePayload *data = promisePayload(promise);
    if (data->state != 3)
      continue;
    const PromiseState adoptedState = promiseState(data->result);
    if (adoptedState == PromiseState::Pending) {
      hasAdoptedPromises_ = true;
      continue;
    }
    data->state = adoptedState == PromiseState::Fulfilled ? 1U : 2U;
    data->result = promiseResult(data->result);
    if (!isUndefined(data->child))
      queuePromiseReaction(promise);
  }
}

inline bool Runtime::hasPendingJobs() {
  if (promiseJobHead_ == 0)
    refreshAdoptedPromises();
  return promiseJobHead_ != 0;
}

inline RunResult Runtime::drainJobs(size_t maximum) {
  clearError();
  if (!ready_ || running_) {
    setError(ErrorCode{37}, nullptr, 0);
    return {false, undefined()};
  }
  stepsRemaining_ = options_.maxSteps;
  beginExecution(kNeverCollect);
  const size_t completed = runJobs(maximum, true);
  running_ = false;
  collectGarbageIfNeeded();
  return {error_.message[0] == '\0', number(static_cast<double>(completed))};
}

inline size_t Runtime::runJobs(size_t maximum, bool outermost) {
  size_t completed = 0;
  while (completed < maximum && hasPendingJobs()) {
    const uint32_t offset = promiseJobHead_;
    Value promise = detail::boxed(detail::Tag::Promise, offset);
    detail::PromisePayload *data = promisePayload(promise);
    if (data == nullptr) {
      setError(ErrorCode{5}, nullptr, 0);
      break;
    }
    promiseJobHead_ = data->nextJob;
    if (promiseJobHead_ == 0) {
      promiseJobTail_ = 0;
    }
    data->nextJob = 0;
    data->queued = 0;
    if ((data->state != 1 && data->state != 2) ||
        isUndefined(data->child)) {
      continue;
    }

    const bool rejected = data->state == 2;
    const Value input = data->result;
    const Value handler = rejected ? data->onRejected : data->onFulfilled;
    const Value child = data->child;
    const uint16_t job = data->job;
    const bool finallyHandler = job == detail::kFinallyJob;
    data->job = 0;
    data->onFulfilled = undefined();
    data->onRejected = undefined();
    data->child = undefined();
    PinScope pins(*this);
    if (outermost) // Neither the queue nor anything else holds these now.
      collectDepth_ = pins.keep(input) && pins.keep(child)
                          ? collectDepthFor(handler)
                          : kNeverCollect;
    if (job == detail::kNextTickJob) {
      const detail::CollectionPayload *owner = collection(input);
      const detail::ValuesPayload *arguments =
          owner != nullptr ? valuesPayload(owner->values) : nullptr;
      callValue(handler, undefined(),
                arguments != nullptr ? valuesData(arguments) : nullptr,
                arguments != nullptr ? arguments->length : 0);
      completed++;
      if (error_.message[0] != '\0')
        break;
      continue;
    }
    if (job >= detail::kAllJob) {
      settleCombined(child, job, static_cast<size_t>(toNumber(handler)), input,
                     rejected);
      if (error_.message[0] != '\0')
        adoptPromise(child, takeFailure(), true);
    } else if (isCallable(handler)) {
      Value output = finallyHandler
                         ? callValue(handler, undefined(), nullptr, 0)
                         : callValue(handler, undefined(), &input, 1);
      if (error_.message[0] != '\0') {
        adoptPromise(child, takeFailure(), true);
      } else {
        adoptPromise(child, finallyHandler ? input : output,
                     finallyHandler ? rejected : false);
      }
    } else {
      adoptPromise(child, input, rejected);
    }
    completed++;
  }
  return completed;
}

inline void Runtime::markOffset(uint32_t offset, uint32_t &workCount,
                                uint32_t &rescan) {
  if (offset < 8 || offset >= heapUsed_) {
    return;
  }
  detail::BlockHeader *block = header(offset);
  if (block->kind == detail::BlockKind::Free || block->marked != 0) {
    return;
  }
  switch (block->kind) {
  case detail::BlockKind::String:
  case detail::BlockKind::Source:
  case detail::BlockKind::Date:
    block->marked = 2; // No outgoing links.
    return;
  default:
    break;
  }
  block->marked = 1;
  if (workCount < options_.maxGcWork) {
    gcWork_[workCount++] = offset;
  } else if (offset < rescan) {
    rescan = offset;
  }
}

inline void Runtime::markValue(Value value, uint32_t &workCount,
                               uint32_t &rescan) {
  switch (detail::tagOf(value)) {
  case detail::Tag::String:
  case detail::Tag::Object:
  case detail::Tag::Array:
  case detail::Tag::Set:
  case detail::Tag::Function:
  case detail::Tag::Promise:
  case detail::Tag::Date:
  case detail::Tag::Error:
  case detail::Tag::Source:
  case detail::Tag::TypedArray:
  case detail::Tag::Map:
  case detail::Tag::Cell:
  case detail::Tag::Accessor:
    markOffset(static_cast<uint32_t>(detail::payloadOf(value)), workCount,
               rescan);
    break;
  case detail::Tag::Resolver:
    markOffset(static_cast<uint32_t>(detail::payloadOf(value) >> 1U),
               workCount, rescan);
    break;
  default:
    break;
  }
}

inline void Runtime::collectGarbage() {
  if (ready_ && !running_)
    markAndSweep();
}

inline void Runtime::markAndSweep() {
  uint32_t workCount = 0;
  // marked: 0 unreached, 1 awaiting a scan, 2 scanned. Blocks that do not fit
  // on the bounded work stack stay at 1; rescan is the lowest such offset.
  uint32_t rescan = heapUsed_;
  for (size_t i = 0; i < bindingCount_; i++) {
    if (bindings_[i].nameOwner != 0) {
      markOffset(bindings_[i].nameOwner, workCount, rescan);
    }
    markValue(bindings_[i].value, workCount, rescan);
  }
  for (size_t i = 0; i < temporaryRootCount_; i++) {
    markValue(temporaryRoots_[i], workCount, rescan);
  }
  for (size_t i = 0; i < options_.maxHostRoots; i++) {
    if (hostRootUsed_[i] != 0) {
      markValue(hostRoots_[i], workCount, rescan);
    }
  }
  // Adopted Promises wait on another Promise and therefore retain themselves.
  // Host operations use explicit roots; queued reactions are rooted below.
  for (uint32_t offset = 8; offset < heapUsed_;
       offset += header(offset)->size) {
    if (header(offset)->kind == detail::BlockKind::Promise) {
      const auto *promise = static_cast<const detail::PromisePayload *>(
          payload(offset));
      if (promise->state == 3) {
        markOffset(offset, workCount, rescan);
      }
    }
  }
  markOffset(promiseJobHead_, workCount, rescan);
  markOffset(moduleHead_, workCount, rescan);
  markValue(lastResult_, workCount, rescan);
  markValue(thisValue_, workCount, rescan);
  markOffset(activeFunction_, workCount, rescan);
  markOffset(activeSource_, workCount, rescan);
  markOffset(processEnv_, workCount, rescan);
  markOffset(processArgv_, workCount, rescan);
  markOffset(templates_, workCount, rescan);
  for (size_t i = 0; i < detail::kBuiltinPrototypes; i++)
    markOffset(prototypes_[i], workCount, rescan);
  if (exceptionPending_)
    markValue(exception_, workCount, rescan);

  while (true) {
    if (workCount == 0) {
      while (rescan < heapUsed_ && header(rescan)->marked != 1)
        rescan += header(rescan)->size;
      if (rescan >= heapUsed_)
        break;
      gcWork_[workCount++] = rescan;
      rescan += header(rescan)->size;
    }
    const uint32_t offset = gcWork_[--workCount];
    detail::BlockHeader *block = header(offset);
    block->marked = 2;
    switch (block->kind) {
    case detail::BlockKind::Object:
    case detail::BlockKind::Map: {
      const auto *object = static_cast<const detail::ObjectPayload *>(
          payload(offset));
      markOffset(object->firstProperty, workCount, rescan);
      markOffset(object->parent, workCount, rescan);
      if (header(offset)->kind == detail::BlockKind::Object &&
          (header(offset)->reserved & detail::kProxy) != 0) {
        markOffset(proxyPayload(offset).target, workCount, rescan);
        markOffset(proxyPayload(offset).handler, workCount, rescan);
      }
      break;
    }
    case detail::BlockKind::Property: {
      const detail::PropertyPayload *property = propertyPayload(offset);
      markOffset(property->next, workCount, rescan);
      markOffset(property->key, workCount, rescan);
      markValue(property->value, workCount, rescan);
      break;
    }
    case detail::BlockKind::Array:
    case detail::BlockKind::Set: {
      const auto *owner = static_cast<const detail::CollectionPayload *>(
          payload(offset));
      markOffset(owner->values, workCount, rescan);
      markOffset(owner->extra, workCount, rescan);
      break;
    }
    case detail::BlockKind::Values: {
      const detail::ValuesPayload *values = valuesPayload(offset);
      const Value *items = valuesData(values);
      for (size_t i = 0; i < values->length; i++) {
        markValue(items[i], workCount, rescan);
      }
      break;
    }
    case detail::BlockKind::Function: {
      auto *function =
          static_cast<detail::FunctionPayload *>(payload(offset));
      markOffset(function->source, workCount, rescan);
      markOffset(function->extra, workCount, rescan);
      markOffset(function->home, workCount, rescan);
      const detail::Capture *captures = functionCaptures(function);
      for (size_t i = 0; i < function->name.reserved; i++)
        markValue(captures[i].value, workCount, rescan);
      break;
    }
    case detail::BlockKind::TypedArray: {
      const auto *array =
          static_cast<const detail::TypedArrayView *>(payload(offset));
      markOffset(array->extra, workCount, rescan);
      if ((block->reserved & detail::kArrayView) != 0)
        markOffset(array->owner, workCount, rescan);
      break;
    }
    case detail::BlockKind::Accessor: {
      const auto *accessor =
          static_cast<const detail::AccessorPayload *>(payload(offset));
      markValue(accessor->getter, workCount, rescan);
      markValue(accessor->setter, workCount, rescan);
      break;
    }
    case detail::BlockKind::Cell:
      markValue(static_cast<const detail::CellPayload *>(payload(offset))->value,
                workCount, rescan);
      break;
    case detail::BlockKind::Promise: {
      const auto *promise = static_cast<const detail::PromisePayload *>(
          payload(offset));
      markValue(promise->result, workCount, rescan);
      markValue(promise->onFulfilled, workCount, rescan);
      markValue(promise->onRejected, workCount, rescan);
      markValue(promise->child, workCount, rescan);
      markOffset(promise->nextJob, workCount, rescan);
      markOffset(promise->extra, workCount, rescan);
      break;
    }
    case detail::BlockKind::Error: {
      const auto *error = static_cast<const detail::ErrorPayload *>(
          payload(offset));
      markValue(error->name, workCount, rescan);
      markValue(error->message, workCount, rescan);
      markOffset(error->extra, workCount, rescan);
      break;
    }
    case detail::BlockKind::Module: {
      const auto *module = static_cast<const detail::ModulePayload *>(
          payload(offset));
      markValue(module->path, workCount, rescan);
      markValue(module->moduleObject, workCount, rescan);
      markValue(module->exportsAlias, workCount, rescan);
      markValue(module->failure, workCount, rescan);
      markOffset(module->source, workCount, rescan);
      markOffset(module->next, workCount, rescan);
      break;
    }
    default:
      break;
    }
  }

  clearPropertyCache();
  for (size_t i = 0; i < kKeyCacheEntries; i++) {
    if (keyCache_[i] != 0 && header(keyCache_[i])->marked == 0)
      keyCache_[i] = 0;
  }
  bool sourceFreed = false;
  for (uint32_t offset = 8; offset < heapUsed_;
       offset += header(offset)->size) {
    detail::BlockHeader *block = header(offset);
    if (block->kind != detail::BlockKind::Free &&
        block->kind != detail::BlockKind::ExternalScratch &&
        block->marked == 0) {
      sourceFreed = sourceFreed || block->kind == detail::BlockKind::Source;
      block->kind = detail::BlockKind::Free;
    }
    block->marked = 0;
  }
  coalesceFreeBlocks();
  allocationDebt_ = 0;
  if (sourceFreed)
    clearSourceCaches(); // Another source may take the same place.
}

inline MemoryStats Runtime::memoryStats() const {
  MemoryStats stats;
  stats.workspaceBytes = workspaceBytes_;
  stats.metadataBytes =
      heap_ != nullptr ? static_cast<size_t>(heap_ - workspace_) : 0;
  stats.heapBytes = heapCapacity_;
  stats.heapUsedBytes = heapUsed_ >= 8 ? heapUsed_ - 8U : 0;
  stats.peakHeapUsedBytes = peakHeapUsed_ >= 8 ? peakHeapUsed_ - 8U : 0;
  stats.bindingCount = bindingCount_;
  size_t freeBytes = heapCapacity_ > heapUsed_ ? heapCapacity_ - heapUsed_ : 0;
  for (uint32_t offset = 8; offset < heapUsed_;
       offset += header(offset)->size) {
    if (header(offset)->kind == detail::BlockKind::Free) {
      freeBytes += header(offset)->size;
    }
  }
  stats.heapFreeBytes = freeBytes;
  return stats;
}

namespace detail {

enum class TokenType : uint8_t {
  End,
  Error,
  Identifier,
  Number,
  String,
  Template,
  Regex,
  LeftParen,
  RightParen,
  LeftBrace,
  RightBrace,
  LeftBracket,
  RightBracket,
  Comma,
  Ellipsis,
  Dot,
  Colon,
  Semicolon,
  Question,
  OptionalChain,
  Arrow,
  Let,
  Var,
  Const,
  Function,
  If,
  Else,
  While,
  Do,
  For,
  Of,
  In,
  Return,
  Break,
  Continue,
  Switch,
  Case,
  Default,
  Try,
  Catch,
  Throw,
  True,
  False,
  Null,
  Undefined,
  Typeof,
  Delete,
  Void,
  New,
  Async,
  Await,
  Instanceof,
  Import,
  Export,
  From,
  This,
  Super,
  Class,
  Extends,
  As,
  Plus,
  Minus,
  Star,
  Slash,
  Percent,
  Power,
  PlusPlus,
  MinusMinus,
  Bang,
  Tilde,
  Assign,
  PlusAssign,
  MinusAssign,
  StarAssign,
  SlashAssign,
  PercentAssign,
  AndAssign,
  OrAssign,
  XorAssign,
  ShiftLeftAssign,
  ShiftRightAssign,
  ShiftRightUnsignedAssign,
  PowerAssign,
  LogicalAndAssign,
  LogicalOrAssign,
  NullishAssign,
  Equal,
  NotEqual,
  StrictEqual,
  StrictNotEqual,
  Less,
  LessEqual,
  Greater,
  GreaterEqual,
  And,
  Or,
  Xor,
  LogicalAnd,
  LogicalOr,
  Nullish,
  ShiftLeft,
  ShiftRight,
  ShiftRightUnsigned,
};

struct Token {
  TokenType type = TokenType::End;
  uint32_t start = 0;
  uint32_t length = 0;
  double number = 0;
  bool newlineBefore = false;
};

// Moves behind the regex literal whose first `/` is before `at`. Returns false
// where that is a division, judging by what stands before it.
inline bool skipRegex(const char *source, uint32_t &at, uint32_t end) {
  auto part = [source](uint32_t i) {
    const uint8_t c = static_cast<uint8_t>(source[i]);
    return isWordCharacter(c) || c == '$' || c >= 0x80U;
  };
  uint32_t before = at - 1U;
  while (before > 0 && static_cast<uint8_t>(source[before - 1U]) <= ' ')
    before--;
  uint32_t word = before;
  while (word > 0 && part(word - 1U))
    word--;
  const char last = before > 0 ? source[before - 1U] : ';';
  if (word < before
          ? (word > 0 && source[word - 1U] == '.') ||
                tagOf(findBuiltin("return typeof case in of delete void throw "
                                  "new else do instanceof await",
                                  BuiltinFunction::Require, source + word,
                                  before - word)) == Tag::Undefined
          : std::strchr(")]'\"`", last) != nullptr ||
                ((last == '+' || last == '-') && before > 1U &&
                 source[before - 2U] == last))
    return false;
  uint32_t close = regexEnd(source, at, end);
  if (close == 0)
    return false;
  while (close < end && part(close))
    close++;
  at = close;
  return true;
}

// Returns the position after the '`' or '}' that closes a template or its
// `${}` expression, or 0 when it is missing or nested too deeply.
inline uint32_t templateEnd(const char *source, uint32_t position, uint32_t end,
                            char closing, uint8_t depth = 0) {
  if (depth > 8)
    return 0;
  uint32_t braces = 0;
  while (position < end) {
    const char c = source[position++];
    if (c == closing && braces == 0)
      return position;
    if (c == '\\') {
      position++;
    } else if (closing == '`') {
      if (c == '$' && position < end && source[position] == '{') {
        position = templateEnd(source, position + 1U, end, '}', depth + 1U);
        if (position == 0)
          return 0;
      }
    } else if (c == '`') {
      position = templateEnd(source, position, end, '`', depth + 1U);
      if (position == 0)
        return 0;
    } else if (c == '\'' || c == '"') {
      while (position < end && source[position] != c)
        position += source[position] == '\\' ? 2U : 1U;
      position++;
    } else if (c == '/') {
      skipRegex(source, position, end);
    } else if (c == '{') {
      braces++;
    } else if (c == '}') {
      braces--;
    }
  }
  return 0;
}

class Lexer {
public:
  Lexer(const char *source, uint32_t begin, uint32_t end,
        LexerCacheEntry *cache = nullptr, uint16_t cacheMask = 0,
        uint32_t sourceOffset = 0)
      : source_(source), position_(begin), end_(end), cache_(cache),
        cacheMask_(cacheMask), sourceOffset_(sourceOffset) {}

  Token next() {
    const uint32_t initialPosition = position_;
    LexerCacheEntry *entry = nullptr;
    if (cache_ != nullptr) {
      const uint32_t hash = sourceOffset_ * UINT32_C(2246822519) ^
                            initialPosition * UINT32_C(3266489917);
      entry = &cache_[hash & cacheMask_];
      if (entry->source == sourceOffset_ &&
          entry->position == initialPosition &&
          (entry->end == end_ ||
           (entry->nextPosition < entry->end &&
            entry->nextPosition < end_))) {
        position_ = entry->nextPosition;
        Token cached;
        cached.type = static_cast<TokenType>(entry->tokenType);
        cached.start = entry->tokenStart;
        cached.length = entry->tokenLength;
        cached.number = entry->number;
        cached.newlineBefore = entry->newlineBefore != 0;
        return cached;
      }
    }

    Token token = scanNext();
    if (entry != nullptr) {
      entry->number = token.number;
      entry->source = sourceOffset_;
      entry->position = initialPosition;
      entry->end = end_;
      entry->nextPosition = position_;
      entry->tokenStart = token.start;
      entry->tokenLength = token.length;
      entry->tokenType = static_cast<uint8_t>(token.type);
      entry->newlineBefore = token.newlineBefore ? 1U : 0U;
    }
    return token;
  }

  void seek(uint32_t position) { position_ = position; }

  Token scanNext() {
    Token token;
    skipTrivia(token.newlineBefore);
    token.start = position_;
    if (position_ >= end_) {
      token.type = TokenType::End;
      return token;
    }
    const char c = source_[position_++];
    if (isIdentifierStart(c)) {
      while (position_ < end_ && isIdentifierPart(source_[position_])) {
        position_++;
      }
      token.length = position_ - token.start;
      token.type = keyword(source_ + token.start, token.length);
      return token;
    }
    if ((c >= '0' && c <= '9') ||
        (c == '.' && position_ < end_ && source_[position_] >= '0' &&
         source_[position_] <= '9')) {
      if (c == '0' && position_ < end_ &&
          (source_[position_] == 'x' || source_[position_] == 'X')) {
        position_++;
        uint64_t value = 0;
        while (position_ < end_ && isHex(source_[position_])) {
          value = value * 16U + hexValue(source_[position_++]);
        }
        token.number = static_cast<double>(value);
      } else if (c == '0' && position_ < end_ &&
                 (source_[position_] == 'b' || source_[position_] == 'B')) {
        position_++;
        uint64_t value = 0;
        while (position_ < end_ &&
               (source_[position_] == '0' || source_[position_] == '1')) {
          value = value * 2U + static_cast<uint64_t>(source_[position_++] - '0');
        }
        token.number = static_cast<double>(value);
      } else {
        while (position_ < end_ && source_[position_] >= '0' &&
               source_[position_] <= '9') {
          position_++;
        }
        if (position_ < end_ && source_[position_] == '.') {
          position_++;
          while (position_ < end_ && source_[position_] >= '0' &&
                 source_[position_] <= '9') {
            position_++;
          }
        }
        if (position_ < end_ &&
            (source_[position_] == 'e' || source_[position_] == 'E')) {
          const uint32_t exponent = position_++;
          if (position_ < end_ &&
              (source_[position_] == '+' || source_[position_] == '-')) {
            position_++;
          }
          const uint32_t digits = position_;
          while (position_ < end_ && source_[position_] >= '0' &&
                 source_[position_] <= '9') {
            position_++;
          }
          if (digits == position_) {
            position_ = exponent;
          }
        }
        token.number = std::strtod(source_ + token.start, nullptr);
      }
      token.type = TokenType::Number;
      token.length = position_ - token.start;
      return token;
    }
    if (c == '\'' || c == '"') {
      const char quote = c;
      bool escaped = false;
      while (position_ < end_) {
        const char current = source_[position_++];
        if (!escaped && current == quote) {
          token.type = TokenType::String;
          token.length = position_ - token.start;
          return token;
        }
        if (!escaped && (current == '\n' || current == '\r')) {
          break;
        }
        if (!escaped && current == '\\') {
          escaped = true;
        } else {
          escaped = false;
        }
      }
      token.type = TokenType::Error;
      token.length = position_ - token.start;
      return token;
    }
    if (c == '`') {
      const uint32_t close = templateEnd(source_, position_, end_, '`');
      position_ = close != 0 ? close : end_;
      token.type = close != 0 ? TokenType::Template : TokenType::Error;
      token.length = position_ - token.start;
      return token;
    }

    auto match = [this](char expected) {
      if (position_ < end_ && source_[position_] == expected) {
        position_++;
        return true;
      }
      return false;
    };
    switch (c) {
    case '(':
      token.type = TokenType::LeftParen;
      break;
    case ')':
      token.type = TokenType::RightParen;
      break;
    case '{':
      token.type = TokenType::LeftBrace;
      break;
    case '}':
      token.type = TokenType::RightBrace;
      break;
    case '[':
      token.type = TokenType::LeftBracket;
      break;
    case ']':
      token.type = TokenType::RightBracket;
      break;
    case ',':
      token.type = TokenType::Comma;
      break;
    case '.':
      if (match('.') && match('.'))
        token.type = TokenType::Ellipsis;
      else
        token.type = TokenType::Dot;
      break;
    case ':':
      token.type = TokenType::Colon;
      break;
    case ';':
      token.type = TokenType::Semicolon;
      break;
    case '?':
      if (match('?')) {
        token.type = match('=') ? TokenType::NullishAssign
                                : TokenType::Nullish;
      } else {
        // `a?.5:b` is a conditional with a fraction, not a chain.
        const bool fraction = position_ + 1U < end_ &&
                              source_[position_ + 1U] >= '0' &&
                              source_[position_ + 1U] <= '9';
        token.type = !fraction && match('.') ? TokenType::OptionalChain
                                             : TokenType::Question;
      }
      break;
    case '+':
      token.type = match('+') ? TokenType::PlusPlus
                              : (match('=') ? TokenType::PlusAssign
                                            : TokenType::Plus);
      break;
    case '-':
      token.type = match('-') ? TokenType::MinusMinus
                              : (match('=') ? TokenType::MinusAssign
                                            : TokenType::Minus);
      break;
    case '*':
      if (match('*'))
        token.type = match('=') ? TokenType::PowerAssign : TokenType::Power;
      else
        token.type = match('=') ? TokenType::StarAssign : TokenType::Star;
      break;
    case '/':
      token.type = skipRegex(source_, position_, end_) ? TokenType::Regex
                   : match('=')                        ? TokenType::SlashAssign
                                                       : TokenType::Slash;
      break;
    case '%':
      token.type = match('=') ? TokenType::PercentAssign : TokenType::Percent;
      break;
    case '!':
      if (match('=')) {
        token.type = match('=') ? TokenType::StrictNotEqual
                                : TokenType::NotEqual;
      } else {
        token.type = TokenType::Bang;
      }
      break;
    case '~':
      token.type = TokenType::Tilde;
      break;
    case '=':
      if (match('>')) {
        token.type = TokenType::Arrow;
      } else if (match('=')) {
        token.type = match('=') ? TokenType::StrictEqual : TokenType::Equal;
      } else {
        token.type = TokenType::Assign;
      }
      break;
    case '<':
      if (match('<'))
        token.type = match('=') ? TokenType::ShiftLeftAssign
                                : TokenType::ShiftLeft;
      else
        token.type = match('=') ? TokenType::LessEqual : TokenType::Less;
      break;
    case '>':
      if (match('>')) {
        if (match('>'))
          token.type = match('=') ? TokenType::ShiftRightUnsignedAssign
                                  : TokenType::ShiftRightUnsigned;
        else
          token.type = match('=') ? TokenType::ShiftRightAssign
                                  : TokenType::ShiftRight;
      } else {
        token.type = match('=') ? TokenType::GreaterEqual : TokenType::Greater;
      }
      break;
    case '&':
      if (match('&'))
        token.type = match('=') ? TokenType::LogicalAndAssign
                                : TokenType::LogicalAnd;
      else
        token.type = match('=') ? TokenType::AndAssign : TokenType::And;
      break;
    case '|':
      if (match('|'))
        token.type = match('=') ? TokenType::LogicalOrAssign
                                : TokenType::LogicalOr;
      else
        token.type = match('=') ? TokenType::OrAssign : TokenType::Or;
      break;
    case '^':
      token.type = match('=') ? TokenType::XorAssign : TokenType::Xor;
      break;
    default:
      token.type = TokenType::Error;
      break;
    }
    token.length = position_ - token.start;
    return token;
  }

  static bool isIdentifierStart(char c) {
    return (isIdentifierPart(c) && (c < '0' || c > '9')) ||
           c == '#'; // Private member
  }
  // Any byte outside ASCII counts as a letter. `char` may be unsigned.
  static bool isIdentifierPart(char c) {
    return c == '_' || c == '$' || (c >= 'a' && c <= 'z') ||
           (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
           static_cast<uint8_t>(c) >= 0x80U;
  }

private:
  const char *source_ = nullptr;
  uint32_t position_ = 0;
  uint32_t end_ = 0;
  LexerCacheEntry *cache_ = nullptr;
  uint16_t cacheMask_ = 0;
  uint32_t sourceOffset_ = 0;

  static bool isHex(char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
           (c >= 'A' && c <= 'F');
  }
  static uint8_t hexValue(char c) {
    if (c >= '0' && c <= '9')
      return static_cast<uint8_t>(c - '0');
    if (c >= 'a' && c <= 'f')
      return static_cast<uint8_t>(c - 'a' + 10);
    return static_cast<uint8_t>(c - 'A' + 10);
  }
  static TokenType keyword(const char *text, uint32_t length) {
    // Identifiers dominate the source interpreter's hot loop. Grouping the
    // fixed keyword set avoids checking every keyword for ordinary names.
    switch (length) {
    case 2:
      if (text[0] == 'i' && text[1] == 'f')
        return TokenType::If;
      if (text[0] == 'd' && text[1] == 'o')
        return TokenType::Do;
      if (text[0] == 'o' && text[1] == 'f')
        return TokenType::Of;
      if (text[0] == 'i' && text[1] == 'n')
        return TokenType::In;
      if (text[0] == 'a' && text[1] == 's')
        return TokenType::As;
      break;
    case 3:
      if (text[0] == 'l' && std::memcmp(text, "let", 3) == 0)
        return TokenType::Let;
      if (text[0] == 'v' && std::memcmp(text, "var", 3) == 0)
        return TokenType::Var;
      if (text[0] == 'f' && std::memcmp(text, "for", 3) == 0)
        return TokenType::For;
      if (text[0] == 't' && std::memcmp(text, "try", 3) == 0)
        return TokenType::Try;
      if (text[0] == 'n' && std::memcmp(text, "new", 3) == 0)
        return TokenType::New;
      break;
    case 4:
      if (text[0] == 'e' && std::memcmp(text, "else", 4) == 0)
        return TokenType::Else;
      if (text[0] == 'c' && std::memcmp(text, "case", 4) == 0)
        return TokenType::Case;
      if (text[0] == 't' && std::memcmp(text, "true", 4) == 0)
        return TokenType::True;
      if (text[0] == 'n' && std::memcmp(text, "null", 4) == 0)
        return TokenType::Null;
      if (text[0] == 't' && std::memcmp(text, "this", 4) == 0)
        return TokenType::This;
      if (text[0] == 'v' && std::memcmp(text, "void", 4) == 0)
        return TokenType::Void;
      if (text[0] == 'f' && std::memcmp(text, "from", 4) == 0)
        return TokenType::From;
      break;
    case 5:
      if (text[0] == 'c' && text[1] == 'o' &&
          std::memcmp(text, "const", 5) == 0)
        return TokenType::Const;
      if (text[0] == 'w' && std::memcmp(text, "while", 5) == 0)
        return TokenType::While;
      if (text[0] == 'b' && std::memcmp(text, "break", 5) == 0)
        return TokenType::Break;
      if (text[0] == 'c' && text[1] == 'a' &&
          std::memcmp(text, "catch", 5) == 0)
        return TokenType::Catch;
      if (text[0] == 't' && std::memcmp(text, "throw", 5) == 0)
        return TokenType::Throw;
      if (text[0] == 'f' && std::memcmp(text, "false", 5) == 0)
        return TokenType::False;
      if (text[0] == 'a' && text[1] == 's' &&
          std::memcmp(text, "async", 5) == 0)
        return TokenType::Async;
      if (text[0] == 'a' && text[1] == 'w' &&
          std::memcmp(text, "await", 5) == 0)
        return TokenType::Await;
      if (text[0] == 's' && std::memcmp(text, "super", 5) == 0)
        return TokenType::Super;
      if (text[0] == 'c' && std::memcmp(text, "class", 5) == 0)
        return TokenType::Class;
      break;
    case 6:
      if (text[0] == 'r' && std::memcmp(text, "return", 6) == 0)
        return TokenType::Return;
      if (text[0] == 's' && std::memcmp(text, "switch", 6) == 0)
        return TokenType::Switch;
      if (text[0] == 't' && std::memcmp(text, "typeof", 6) == 0)
        return TokenType::Typeof;
      if (text[0] == 'd' && std::memcmp(text, "delete", 6) == 0)
        return TokenType::Delete;
      if (text[0] == 'i' && std::memcmp(text, "import", 6) == 0)
        return TokenType::Import;
      if (text[0] == 'e' && std::memcmp(text, "export", 6) == 0)
        return TokenType::Export;
      break;
    case 7:
      if (text[0] == 'd' && std::memcmp(text, "default", 7) == 0)
        return TokenType::Default;
      if (text[0] == 'e' && std::memcmp(text, "extends", 7) == 0)
        return TokenType::Extends;
      break;
    case 8:
      if (text[0] == 'f' && std::memcmp(text, "function", 8) == 0)
        return TokenType::Function;
      if (text[0] == 'c' && std::memcmp(text, "continue", 8) == 0)
        return TokenType::Continue;
      break;
    case 9:
      if (std::memcmp(text, "undefined", 9) == 0)
        return TokenType::Undefined;
      break;
    case 10:
      if (std::memcmp(text, "instanceof", 10) == 0)
        return TokenType::Instanceof;
      break;
    default:
      break;
    }
    return TokenType::Identifier;
  }

  void skipTrivia(bool &newline) {
    while (position_ < end_) {
      const char c = source_[position_];
      if (c == ' ' || c == '\t' || c == '\f' || c == '\v') {
        position_++;
      } else if (c == '\r' || c == '\n') {
        newline = true;
        if (c == '\r' && position_ + 1U < end_ &&
            source_[position_ + 1U] == '\n') {
          position_++;
        }
        position_++;
      } else if (c == '/' && position_ + 1U < end_ &&
                 source_[position_ + 1U] == '/') {
        position_ += 2U;
        while (position_ < end_ && source_[position_] != '\n' &&
               source_[position_] != '\r') {
          position_++;
        }
      } else if (c == '/' && position_ + 1U < end_ &&
                 source_[position_ + 1U] == '*') {
        position_ += 2U;
        while (position_ + 1U < end_ &&
               !(source_[position_] == '*' &&
                 source_[position_ + 1U] == '/')) {
          if (source_[position_] == '\n') {
            newline = true;
          }
          position_++;
        }
        if (position_ + 1U < end_) {
          position_ += 2U;
        }
      } else {
        break;
      }
    }
  }
};

// Walks over source text for the names in it, much faster than the lexer. It
// expects text that has been parsed before, or stops at whatever it finds odd.
class NameScanner {
public:
  static constexpr char kEnd = '\0';
  static constexpr char kName = 'a';
  static constexpr char kLiteral = '0'; // Number, string or whole template.
  static constexpr char kArrow = '>';   // `=>`; a plain `>` reads as '<'.
  static constexpr char kSpread = '_';

  uint32_t start = 0; // Of the item returned last; position is its end.
  uint32_t position = 0;
  uint32_t braces = 0; // Open right now, leaving out those of templates.

  // Template expressions are entered only on request.
  NameScanner(const char *source, uint32_t begin, uint32_t end, bool templates)
      : position(begin), source_(source), end_(end), templates_(templates) {}

  // Returns one of the kinds above, or the punctuation character itself.
  char next() {
    while (position < end_) {
      if (inTemplate_ && !enterExpression())
        continue;
      start = position;
      if (position >= end_)
        break;
      const char c = source_[position++];
      if (Lexer::isIdentifierStart(c)) {
        while (position < end_ && Lexer::isIdentifierPart(source_[position]))
          position++;
        return kName;
      }
      switch (c) {
      case ' ':
      case '\t':
      case '\f':
      case '\v':
      case '\r':
      case '\n':
        continue;
      case '/':
        if (skipComment())
          continue;
        return skipRegex(source_, position, end_) ? kLiteral : c;
      case '\'':
      case '"':
        while (position < end_ && source_[position] != c)
          position += source_[position] == '\\' ? 2U : 1U;
        position++;
        return kLiteral;
      case '`':
        if (!templates_ || depth_ >= sizeof(braces_) / sizeof(braces_[0])) {
          const uint32_t close = templateEnd(source_, position, end_, '`');
          position = close != 0 ? close : end_;
          return kLiteral;
        }
        braces_[depth_++] = 0;
        inTemplate_ = true;
        continue;
      case '{':
        if (depth_ > 0)
          braces_[depth_ - 1U]++;
        braces++;
        return c;
      case '}':
        if (depth_ > 0 && braces_[depth_ - 1U] == 0) {
          inTemplate_ = true;
          continue;
        }
        if (depth_ > 0)
          braces_[depth_ - 1U]--;
        if (braces > 0)
          braces--;
        return c;
      case '=':
        if (position < end_ && source_[position] == '>') {
          position++;
          return kArrow;
        }
        return c;
      case '>':
        return '<';
      case '.':
        if (position + 1U < end_ && source_[position] == '.' &&
            source_[position + 1U] == '.') {
          position += 2U;
          return kSpread;
        }
        if (position >= end_ || source_[position] < '0' ||
            source_[position] > '9')
          return c;
        break;
      default:
        if (c < '0' || c > '9')
          return c;
      }
      while (position < end_ && (Lexer::isIdentifierPart(source_[position]) ||
                                 source_[position] == '.'))
        position++;
      return kLiteral;
    }
    start = end_;
    return kEnd;
  }

  // The next name that may stand for a variable, leaving out `.name` and most
  // `name:` keys. Returns false at the end.
  bool nextVariable() {
    while (true) {
      const char kind = next();
      if (kind == kEnd)
        return false;
      const char before = previous_;
      previous_ = kind;
      if (kind == kName && before != '.' &&
          !((before == '{' || before == ',') && colonAhead()))
        return true;
    }
  }

  uint32_t length() const { return position - start; }

  bool is(const char *word) const {
    const size_t size = std::strlen(word);
    return size == length() && std::memcmp(source_ + start, word, size) == 0;
  }

  // Moves behind the bracket that closes the one returned last.
  void skipGroup() {
    for (uint32_t open = 1; open > 0;) {
      const char kind = next();
      if (kind == kEnd)
        return;
      if (kind == '(' || kind == '[' || kind == '{')
        open++;
      else if (kind == ')' || kind == ']' || kind == '}')
        open--;
    }
  }

private:
  const char *source_ = nullptr;
  uint32_t end_ = 0;
  uint16_t braces_[8] = {}; // Open braces inside each `${}` being read.
  uint8_t depth_ = 0;
  bool inTemplate_ = false;
  bool templates_ = false;
  char previous_ = ';';

  bool enterExpression() {
    while (position < end_) {
      const char c = source_[position++];
      if (c == '\\') {
        position++;
      } else if (c == '`') {
        depth_--;
        inTemplate_ = false;
        return true;
      } else if (c == '$' && position < end_ && source_[position] == '{') {
        position++;
        inTemplate_ = false;
        return true;
      }
    }
    return false;
  }

  bool skipComment() {
    if (position >= end_ ||
        (source_[position] != '/' && source_[position] != '*'))
      return false;
    if (source_[position] == '/') {
      while (position < end_ && source_[position] != '\n' &&
             source_[position] != '\r')
        position++;
      return true;
    }
    position++;
    while (position + 1U < end_ &&
           !(source_[position] == '*' && source_[position + 1U] == '/'))
      position++;
    position += 2U;
    return true;
  }

  bool colonAhead() const {
    uint32_t at = position;
    while (at < end_ && (source_[at] == ' ' || source_[at] == '\n' ||
                         source_[at] == '\r' || source_[at] == '\t'))
      at++;
    return at < end_ && source_[at] == ':';
  }
};

} // namespace detail

class Parser {
public:
  enum class FlowKind : uint8_t { Normal, Return, Break, Continue };
  struct Flow {
    Flow(FlowKind kind = FlowKind::Normal, Value value = {}, uint32_t label = 0)
        : kind(kind), label(label), value(value) {}
    FlowKind kind;
    uint32_t label; // Where `break` or `continue` names one, or 0.
    Value value;
  };

  Parser(Runtime &runtime, uint32_t sourceOffset, uint32_t begin,
         uint32_t end, bool functionBody = false, bool loopBody = false,
         bool asyncBody = false, bool switchBody = false)
      : runtime_(runtime), sourceOffset_(sourceOffset),
        source_(runtime.sourceData(sourceOffset)),
        lexer_(source_, begin, end, runtime.lexerCache_,
               runtime.lexerCacheMask_, sourceOffset),
        end_(end), functionBody_(functionBody), loopBody_(loopBody),
        asyncBody_(asyncBody), switchBody_(switchBody) {
    token_ = lexer_.next();
  }

  Flow program(bool execute = true);
  Flow statement(bool execute);
  Value expression(bool execute = true) { return sequence(execute).value; }

private:
  friend class Runtime;

  class NestingGuard {
  public:
    explicit NestingGuard(Parser &parser);
    ~NestingGuard();
    explicit operator bool() const { return entered_; }

  private:
    Parser &parser_;
    bool entered_ = false;
  };

  // Protects what a `for...of` or `for...in` loop keeps between its passes.
  class LoopRoots {
  public:
    LoopRoots(Runtime &runtime, Value iterable)
        : runtime_(runtime), first_(runtime.temporaryRootCount_),
          active_(runtime.callDepth_ == runtime.collectDepth_) {
      if (active_ && first_ + 3U > runtime.options_.maxTemporaryRoots) {
        runtime.collectDepth_ = Runtime::kNeverCollect;
        active_ = false;
      }
      if (!active_)
        return;
      runtime.temporaryRootCount_ += 3U;
      runtime.temporaryRoots_[first_] = iterable;
      runtime.temporaryRoots_[first_ + 1U] = runtime.undefined();
      runtime.temporaryRoots_[first_ + 2U] = runtime.undefined();
    }
    ~LoopRoots() { runtime_.temporaryRootCount_ = first_; }

    void collect(Value item, uint32_t cursor) {
      if (!active_)
        return;
      runtime_.temporaryRoots_[first_ + 1U] = item;
      // The property may have been deleted, which leaves nothing else to it.
      runtime_.temporaryRoots_[first_ + 2U] =
          detail::boxed(detail::Tag::Object, cursor);
      runtime_.collectInLoop();
    }

  private:
    Runtime &runtime_;
    uint16_t first_ = 0;
    bool active_ = false;
  };

  enum class ReferenceKind : uint8_t {
    None,
    Binding,
    Property,
    ModuleExportsAlias,
  };
  struct Reference {
    Value receiver = {};
    int64_t index = 0;
    Runtime::NameRef name = {};
    uint16_t binding = 0;
    ReferenceKind kind = ReferenceKind::None;
    bool numeric = false;
    bool privateName = false;
  };
  struct Expression {
    Value value = {};
    Reference reference = {};
  };
  struct Span {
    uint32_t begin = 0;
    uint32_t end = 0;
  };
  enum class PatternMode : uint8_t {
    Validate,
    Declare,
    DeclareConst,
    DeclareVariable,
    // Only announces the names, see hoist().
    HoistVariable,
    HoistLet,
    HoistConst,
    Assign,
  };
  static bool declares(PatternMode mode) {
    return mode != PatternMode::Validate && mode != PatternMode::Assign;
  }
  enum class BinaryPrecedence : uint8_t {
    None,
    LogicalOr,
    Nullish,
    LogicalAnd,
    BitwiseOr,
    BitwiseXor,
    BitwiseAnd,
    Equality,
    Relational,
    Shift,
    Additive,
    Multiplicative,
    Power,
  };

  Runtime &runtime_;
  uint32_t sourceOffset_ = 0;
  const char *source_ = nullptr;
  detail::Lexer lexer_;
  detail::Token token_ = {};
  uint32_t end_ = 0;
  bool functionBody_ = false;
  bool loopBody_ = false;
  bool asyncBody_ = false;
  bool switchBody_ = false;
  uint32_t label_ = 0; // Of the statement that is about to start, plus one.
  bool allowMissingIdentifier_ = false;
  uint8_t statementDepth_ = 0;
  uint32_t previousStart_ = 0; // Where the token before token_ starts.
  static constexpr uint8_t kCaptureMark = 0x80; // Temporary Binding::constant bit.

  bool advance();
  bool accept(detail::TokenType type);
  bool expect(detail::TokenType type, ErrorCode code);
  void syntax(ErrorCode code);
  detail::TokenType peekType() const;
  bool identifierToken(detail::TokenType type) const;
  bool propertyName(detail::TokenType type) const;
  bool startsStatement(detail::TokenType type) const;
  void terminator();
  Flow block(bool execute, bool createScope = true);
  detail::SkipSpan *skipSpan(uint32_t begin) const;
  detail::SkipSpan *knownBlock(uint32_t begin) const;
  bool jumpToBlockEnd(uint32_t begin);
  void rememberBlockEnd(uint32_t begin);
  void skipStatements(uint32_t begin);
  Span skipBody();
  // Text that no longer than this is searched for names used before their
  // declaration; anything longer is assumed to have some.
  static constexpr uint32_t kMaxHoistingAnalysis = 4096;
  bool findDeclarations(Span text, bool functionLevel, bool analyze);
  bool declarationFound(Span text, Span name, PatternMode mode, bool analyze);
  bool usedBefore(uint32_t begin, Span name, bool variable) const;
  bool usedInside(Span name, uint32_t end) const;
  void hoistName(Span name, PatternMode mode, Value value);
  void hoist(Span text, bool functionLevel);
  void hoistBlock(uint32_t begin);
  void hoistFunction(detail::FunctionPayload &function);
  Flow declaration(bool execute, bool consumeEnd = true);
  Flow functionDeclaration(bool execute, bool asyncBody);
  Flow importStatement(bool execute);
  Flow exportStatement(bool execute);
  Flow ifStatement(bool execute);
  Flow whileStatement(bool execute);
  bool sameLabel(uint32_t used, uint32_t own) const;
  bool endsLoop(const Flow &flow, uint32_t label, Flow &result);
  uint32_t takeLabel() {
    const uint32_t label = label_;
    label_ = 0;
    return label;
  }
  Flow doWhileStatement(bool execute);
  Flow forStatement(bool execute);
  Flow switchStatement(bool execute);
  Flow returnStatement(bool execute);
  Flow tryStatement(bool execute);
  Flow finallyBlock(Span body, Flow before);
  Flow throwStatement(bool execute);
  Span captureStatement();
  Flow executeStatementSpan(Span span, bool loopBody, bool switchBody = false);
  Value executeExpressionSpan(Span span);
  bool requireIterable(Value &value);
  Value iterableItems(Value value);
  size_t iterableLength(Value iterable) const;
  bool keyAt(Value iterable, size_t index, uint32_t &cursor, Value *key);
  size_t keyCount(Value iterable) const;
  bool appendSpread(Value iterable, Value *values, size_t &count,
                    size_t capacity);
  bool moduleTopLevel() const;

  Expression assignment(bool execute);
  Expression sequence(bool execute);
  Expression destructuringAssignment(bool execute);
  Expression conditional(bool execute);
  Expression binary(
      bool execute,
      BinaryPrecedence minimumPrecedence = BinaryPrecedence::LogicalOr);
  Expression unary(bool execute);
  // Inlined into its only caller: a frame less per nested expression.
  [[gnu::always_inline]] Expression postfix(bool execute, bool constructing);
  Expression primary(bool execute);
  // Up to this many parameters fit the array that callers provide.
  static constexpr size_t kMaxParameters = 16;
  size_t parameterList(detail::ParameterSpan *parameters, ErrorCode invalid,
                       ErrorCode tooMany);
  Expression arrowFunction(bool execute,
                           const detail::ParameterSpan *parameters,
                           size_t parameterCount, bool asyncBody = false);
  Expression parenthesizedArrow(bool execute, bool asyncBody);
  Expression asyncArrowFunction(bool execute);
  Expression traditionalFunction(bool execute, uint16_t flags,
                                 detail::ParameterSpan *parsedName);
  Expression functionTail(bool execute, uint16_t flags,
                          detail::ParameterSpan name, uint32_t home = 0);
  Value closure(Span body, const detail::ParameterSpan *parameters,
                size_t parameterCount, uint16_t flags,
                detail::ParameterSpan name, uint32_t home = 0);
  size_t markCaptures(Span text, const detail::ParameterSpan *parameters,
                      size_t parameterCount, detail::ParameterSpan name,
                      uint16_t firstBinding, bool *usesThis);
  // A property name as written, or as computed at run time.
  struct PropertyKey {
    const char *data = nullptr;
    size_t length = 0;
    detail::Token token = {};
    bool named = false; // A plain word rather than a string or expression.
  };
  bool propertyKey(bool execute, PropertyKey &key);
  bool modifier(const char *word) const;
  bool namedMember(Expression &result, bool run, ErrorCode code);
  // A class body is read once for its methods. Its fields are read again
  // whenever they have to be initialised.
  enum class ClassPass : uint8_t { Methods, InstanceFields, StaticFields };
  struct ClassParts {
    uint32_t prototype = 0;
    uint32_t statics = 0; // Created on demand.
    Value constructor = {};
    detail::ParameterSpan name = {};
    uint16_t flags = 0; // Of the constructor
    bool instanceFields = false;
    bool staticFields = false;
  };
  Value classValue(bool execute);
  Value classDefinition(bool execute, bool global);
  void classMembers(ClassPass pass, ClassParts &parts);
  uint32_t classStatics(ClassParts &parts);
  Flow classDeclaration(bool execute);
  Value readVariable(int binding, uint32_t offset);
  Expression arrayLiteral(bool execute);
  Expression objectLiteral(bool execute);
  Value stringLiteral(const detail::Token &token);
  bool decodeText(uint32_t begin, uint32_t end, char *output, size_t &written);
  // With `arguments`, fills in those of a tagged template instead.
  Value templateLiteral(const detail::Token &token, bool execute,
                        Value *arguments = nullptr, size_t *count = nullptr);
  Value taggedStrings(const Span *parts, size_t count);
  Value applyBinary(detail::TokenType operation, Value left, Value right,
                    bool execute);
  bool store(const Reference &reference, Value value);
  bool holds(const Reference &reference, Value value);
  bool patternAssignmentAhead() const;
  bool pattern(Value value, PatternMode mode, bool execute);
  bool patternLeaf(Value value, PatternMode mode, bool execute);
  bool patternItem(Value value, PatternMode mode, bool execute);
  bool declareName(const detail::Token &name, Value value, PatternMode mode);
  bool applyPatternSpan(Span span, Value value, PatternMode mode);
  Value currentValue(const Expression &expression) const {
    return expression.value;
  }
};

inline bool Parser::advance() {
  if (!runtime_.step(source_, token_.start)) {
    token_.type = detail::TokenType::End; // Or `accept` loops would never end.
    return false;
  }
  previousStart_ = token_.start;
  token_ = lexer_.next();
  if (token_.type == detail::TokenType::Error) {
    syntax(ErrorCode{38});
    return false;
  }
  return true;
}

inline bool Parser::accept(detail::TokenType type) {
  if (token_.type != type) {
    return false;
  }
  advance();
  return true;
}

inline bool Parser::expect(detail::TokenType type, ErrorCode code) {
  if (!accept(type)) {
    syntax(code);
    return false;
  }
  return true;
}

inline void Parser::syntax(ErrorCode code) {
  runtime_.setError(code, source_, token_.start);
}

inline detail::TokenType Parser::peekType() const {
  detail::Lexer copy = lexer_;
  return copy.next().type;
}

inline bool Parser::identifierToken(detail::TokenType type) const {
  return type == detail::TokenType::Identifier || type == detail::TokenType::Of ||
         type == detail::TokenType::In || type == detail::TokenType::Try ||
         type == detail::TokenType::Catch || type == detail::TokenType::Throw ||
         type == detail::TokenType::Switch || type == detail::TokenType::Case ||
         type == detail::TokenType::Default || type == detail::TokenType::Delete ||
         type == detail::TokenType::Void ||
         type == detail::TokenType::Instanceof ||
         type == detail::TokenType::Import ||
         type == detail::TokenType::Export ||
         type == detail::TokenType::From || type == detail::TokenType::As;
}

// Any keyword may name a property, as in `options.default`.
inline bool Parser::propertyName(detail::TokenType type) const {
  return type == detail::TokenType::Identifier ||
         (type >= detail::TokenType::Let && type <= detail::TokenType::As);
}

inline bool Parser::startsStatement(detail::TokenType type) const {
  using T = detail::TokenType;
  return type == T::Let || type == T::Var || type == T::Const ||
         type == T::If ||
         type == T::While || type == T::Do || type == T::For ||
         type == T::Return || type == T::Break || type == T::Continue ||
         type == T::Switch || type == T::Try || type == T::Throw ||
         type == T::Import || type == T::Export || type == T::LeftBrace ||
         type == T::Function || type == T::Async || type == T::Class;
}

inline bool Parser::moduleTopLevel() const {
  return !functionBody_ && statementDepth_ == 1 &&
         runtime_.isModuleSource(sourceOffset_);
}

inline void Parser::terminator() {
  if (accept(detail::TokenType::Semicolon)) {
    return;
  }
  if (token_.type == detail::TokenType::End ||
      token_.type == detail::TokenType::RightBrace || token_.newlineBefore ||
      startsStatement(token_.type)) {
    return;
  }
  syntax(ErrorCode{39});
}

inline Parser::NestingGuard::NestingGuard(Parser &parser) : parser_(parser) {
  if (parser_.runtime_.parseDepth_ >=
          parser_.runtime_.options_.maxParseDepth ||
      parser_.runtime_.nativeStackExhausted()) {
    parser_.syntax(ErrorCode{40});
    return;
  }
  parser_.runtime_.parseDepth_++;
  parser_.statementDepth_++;
  entered_ = true;
}

inline Parser::NestingGuard::~NestingGuard() {
  if (entered_ && parser_.runtime_.parseDepth_ > 0) {
    parser_.runtime_.parseDepth_--;
    parser_.statementDepth_--;
  }
}

inline Value Parser::stringLiteral(const detail::Token &token) {
  if (token.length < 2) {
    syntax(ErrorCode{41});
    return runtime_.undefined();
  }
  const size_t maximum = token.length - 2U;
  char *output = nullptr;
  Value value = runtime_.makeStringBuffer(maximum, &output);
  if (output == nullptr) {
    return runtime_.undefined();
  }
  size_t written = 0;
  if (!decodeText(token.start + 1U, token.start + token.length - 1U, output,
                  written))
    return runtime_.undefined();
  runtime_.setTextLength(value, written);
  return value;
}

// Decodes the escapes of string and template text; the result never outgrows
// the source.
inline bool Parser::decodeText(uint32_t begin, uint32_t end, char *output,
                               size_t &written) {
  for (uint32_t i = begin; i < end; i++) {
    unsigned char c = static_cast<unsigned char>(source_[i]);
    if (c != '\\') {
      output[written++] = static_cast<char>(c);
      continue;
    }
    if (++i >= end) {
      syntax(ErrorCode{42});
      return false;
    }
    c = static_cast<unsigned char>(source_[i]);
    switch (c) {
    case 'n':
      output[written++] = '\n';
      break;
    case 'r':
      output[written++] = '\r';
      break;
    case 't':
      output[written++] = '\t';
      break;
    case 'b':
      output[written++] = '\b';
      break;
    case 'f':
      output[written++] = '\f';
      break;
    case 'v':
      output[written++] = '\v';
      break;
    case '0':
      output[written++] = '\0';
      break;
    case 'x': {
      if (i + 2U >= end || detail::hexDigit(source_[i + 1U]) < 0 ||
          detail::hexDigit(source_[i + 2U]) < 0) {
        syntax(ErrorCode{43});
        return false;
      }
      detail::appendUtf8(
          static_cast<uint32_t>(detail::hexDigit(source_[i + 1U]) * 16 +
                                detail::hexDigit(source_[i + 2U])),
          output, written);
      i += 2U;
      break;
    }
    case 'u': {
      size_t position = i + 1U;
      if (position < end && source_[position] == '{') {
        uint32_t code = 0;
        const size_t digits = ++position;
        while (position < end && detail::hexDigit(source_[position]) >= 0 &&
               code <= 0x10ffffU) {
          code = code * 16U +
                 static_cast<uint32_t>(detail::hexDigit(source_[position++]));
        }
        if (position >= end || position == digits ||
            source_[position] != '}') {
          syntax(ErrorCode{44});
          return false;
        }
        detail::appendUtf8(code, output, written);
        i = static_cast<uint32_t>(position);
        break;
      }
      if (!detail::decodeUnicodeEscape(source_, position, end, output,
                                       written)) {
        syntax(ErrorCode{44});
        return false;
      }
      i = static_cast<uint32_t>(position - 1U);
      break;
    }
    default:
      output[written++] = static_cast<char>(c);
      break;
    }
  }
  return true;
}

// Libraries recognize a tagged template by its array of strings, so each place
// in a script keeps its own.
inline Value Parser::taggedStrings(const Span *parts, size_t count) {
  char key[12];
  std::snprintf(key, sizeof(key), "%lu",
                static_cast<unsigned long>(sourceOffset_ + parts[0].begin));
  if (runtime_.templates_ == 0)
    runtime_.templates_ = runtime_.offsetOf(runtime_.makeObject());
  const Value known = detail::boxed(detail::Tag::Object, runtime_.templates_);
  Value strings = runtime_.objectGet(known, key);
  if (!runtime_.isUndefined(strings))
    return strings;
  strings = runtime_.makeArray(count);
  const Value raw = runtime_.makeArray(count);
  for (size_t i = 0; i < count; i++) {
    const size_t length = parts[i].end - parts[i].begin;
    char *output = nullptr;
    Value text = runtime_.makeStringBuffer(length, &output);
    size_t written = 0;
    if (output == nullptr)
      return text;
    if (decodeText(parts[i].begin, parts[i].end, output, written)) {
      runtime_.setTextLength(text, written);
    } else { // Only the raw text may have unknown escapes.
      runtime_.clearError();
      text = runtime_.undefined();
    }
    runtime_.arrayPush(strings, text);
    runtime_.arrayPush(
        raw, written == length
                 ? text
                 : runtime_.makeString(source_ + parts[i].begin, length));
  }
  runtime_.setProperty(strings, "raw", 3, raw);
  runtime_.objectSet(known, key, strings);
  return strings;
}

inline Value Parser::templateLiteral(const detail::Token &token, bool execute,
                                     Value *arguments, size_t *count) {
  if (token.length < 2) {
    syntax(ErrorCode{45});
    return runtime_.undefined();
  }
  struct Part {
    uint32_t begin = 0;
    uint32_t end = 0;
    Value expression = {};
  } parts[16];
  size_t partCount = 0;
  Runtime::PinScope pins(runtime_);
  const uint32_t contentEnd = token.start + token.length - 1U;
  uint32_t segmentBegin = token.start + 1U;
  uint32_t scan = segmentBegin;
  while (scan < contentEnd && runtime_.error_.message[0] == '\0') {
    if (source_[scan] == '\\') {
      scan += scan + 1U < contentEnd ? 2U : 1U;
      continue;
    }
    if (source_[scan] != '$' || scan + 1U >= contentEnd ||
        source_[scan + 1U] != '{') {
      scan++;
      continue;
    }
    if (partCount >= sizeof(parts) / sizeof(parts[0])) {
      syntax(ErrorCode{46});
      break;
    }
    const uint32_t expressionBegin = scan + 2U;
    // Points at the closing brace, or wraps when it is missing.
    const uint32_t expressionEnd =
        detail::templateEnd(source_, expressionBegin, contentEnd, '}') - 1U;
    if (expressionEnd >= contentEnd) {
      syntax(ErrorCode{47});
      break;
    }
    Parser nested(runtime_, sourceOffset_, expressionBegin, expressionEnd,
                  functionBody_, loopBody_, asyncBody_);
    Value expression = nested.expression(execute);
    if (nested.token_.type != detail::TokenType::End &&
        runtime_.error_.message[0] == '\0') {
      nested.syntax(ErrorCode{48});
    }
    parts[partCount++] = {segmentBegin, scan,
                          !execute               ? runtime_.undefined()
                          : arguments != nullptr ? expression
                                                 : runtime_.toStringValue(
                                                       expression)};
    pins.add(parts[partCount - 1U].expression);
    scan = expressionEnd + 1U;
    segmentBegin = scan;
  }
  if (runtime_.error_.message[0] != '\0' || !execute)
    return runtime_.undefined();

  if (arguments != nullptr) {
    Span spans[sizeof(parts) / sizeof(parts[0]) + 1U];
    for (size_t i = 0; i < partCount; i++) {
      spans[i] = {parts[i].begin, parts[i].end};
      arguments[i + 1U] = parts[i].expression;
    }
    spans[partCount] = {segmentBegin, contentEnd};
    *count = partCount + 1U;
    return arguments[0] = taggedStrings(spans, *count);
  }

  // Decoding never grows the text, so its source length is enough.
  size_t total = contentEnd - segmentBegin;
  for (size_t i = 0; i < partCount; i++) {
    total += parts[i].end - parts[i].begin;
    total += runtime_.stringView(parts[i].expression).size;
  }
  char *output = nullptr;
  Value result = runtime_.makeStringBuffer(total, &output);
  if (output == nullptr)
    return runtime_.undefined();
  size_t written = 0;
  for (size_t i = 0; i < partCount; i++) {
    if (!decodeText(parts[i].begin, parts[i].end, output, written))
      return runtime_.undefined();
    const StringView expression = runtime_.stringView(parts[i].expression);
    std::memcpy(output + written, expression.data, expression.size);
    written += expression.size;
  }
  if (!decodeText(segmentBegin, contentEnd, output, written))
    return runtime_.undefined();
  runtime_.setTextLength(result, written);
  return result;
}

// Reads parameters up to the closing parenthesis.
inline size_t Parser::parameterList(detail::ParameterSpan *parameters,
                                    ErrorCode invalid, ErrorCode tooMany) {
  using T = detail::TokenType;
  size_t count = 0;
  while (token_.type != T::RightParen) {
    if (count >= kMaxParameters) {
      syntax(tooMany);
      break;
    }
    const bool rest = accept(T::Ellipsis);
    const detail::Token first = token_;
    if (!patternItem(runtime_.undefined(), PatternMode::Declare, false)) {
      syntax(invalid);
      break;
    }
    // A plain name is followed by its separator with nothing in between.
    const bool plain = identifierToken(first.type) && previousStart_ == first.start;
    const uint32_t length = plain ? first.length : token_.start - first.start;
    if (length > UINT16_MAX) {
      syntax(tooMany);
      break;
    }
    parameters[count++] = {
        first.start, static_cast<uint16_t>(length),
        static_cast<uint16_t>((rest ? detail::kRestParameter : 0) |
                              (plain ? detail::kPlainParameter : 0))};
    if (rest && token_.type != T::RightParen)
      syntax(ErrorCode{227});
    if (rest || !accept(T::Comma))
      break;
  }
  expect(T::RightParen, ErrorCode{53});
  return count;
}

// Finds the variables of the enclosing function that the text mentions and
// flags their bindings. Returns how many there are.
inline size_t Parser::markCaptures(Span text,
                                   const detail::ParameterSpan *parameters,
                                   size_t parameterCount,
                                   detail::ParameterSpan name,
                                   uint16_t firstBinding, bool *usesThis) {
  size_t captured = 0;
  detail::NameScanner scan(source_, text.begin, text.end, true);
  while (scan.nextVariable()) {
    const char *word = source_ + scan.start;
    const uint32_t length = scan.length();
    auto same = [this, word, length](const detail::ParameterSpan &span) {
      return span.length == length &&
             std::memcmp(source_ + span.start, word, length) == 0;
    };
    if (scan.is("this") || scan.is("super"))
      *usesThis = true;
    bool own = same(name);
    for (size_t i = 0; !own && i < parameterCount; i++)
      own = same(parameters[i]);
    if (own)
      continue;
    for (size_t i = runtime_.bindingCount_; i > firstBinding; i--) {
      detail::Binding &binding = runtime_.bindings_[i - 1U];
      if (binding.nameLength != length || binding.name[0] != word[0] ||
          std::memcmp(binding.name, word, length) != 0)
        continue;
      if ((binding.constant & kCaptureMark) == 0) {
        binding.constant |= kCaptureMark;
        captured++;
      }
      break;
    }
  }
  return captured;
}

// Creates a function together with the enclosing variables it uses. Constants
// are copied. Others move into a cell that the function and the running scope
// share; only the variables mentioned are kept alive, not the whole scope.
inline Value Parser::closure(Span body, const detail::ParameterSpan *parameters,
                             size_t parameterCount, uint16_t flags,
                             detail::ParameterSpan name, uint32_t home) {
  const bool arrow = (flags & detail::kArrowFunction) != 0;
  const detail::FunctionPayload *outer =
      arrow && runtime_.callDepth_ != 0
          ? runtime_.functionPayload(detail::boxed(detail::Tag::Function,
                                                   runtime_.activeFunction_))
          : nullptr;
  if (outer != nullptr && (outer->flags & detail::kHasSuper) != 0)
    home = outer->home;
  const uint16_t first = runtime_.callDepth_ != 0
                             ? runtime_.frameBase_
                             : runtime_.globalBindingCount_;
  size_t captured = 0;
  detail::SkipSpan *known = (flags & detail::kExpressionBody) == 0
                                ? knownBlock(body.begin - 1U)
                                : nullptr;
  if (known != nullptr) {
    if ((known->source & detail::kBlockHoistingKnown) != 0)
      flags |= detail::kHoistingKnown;
    if ((known->source & detail::kBlockHoistingNeeded) != 0)
      flags |= detail::kHoistingNeeded;
  }
  bool usesThis = false;
  if (runtime_.bindingCount_ > first || outer != nullptr) {
    if (known == nullptr || (known->source & detail::kCapturesNothing) == 0) {
      const Span text{parameterCount > 0 ? parameters[0].start : body.begin,
                      body.end};
      const bool selfName = (flags & detail::kNoSelfName) == 0;
      captured = markCaptures(text, parameters, parameterCount,
                              selfName ? name : detail::ParameterSpan{}, first,
                              &usesThis);
      if (captured == 0 && !usesThis && known != nullptr)
        known->source |= detail::kCapturesNothing;
      usesThis = usesThis && outer != nullptr;
    }
  }
  if (usesThis)
    flags |= detail::kCapturesThis;
  const Value result = runtime_.makeFunction(
      sourceOffset_, body.begin, body.end, parameters, parameterCount, flags,
      name, captured + (usesThis ? 1U : 0U), home);
  detail::FunctionPayload *function = runtime_.functionPayload(result);
  detail::Capture *capture =
      function != nullptr ? runtime_.functionCaptures(function) : nullptr;
  if (usesThis && capture != nullptr)
    (capture++)->value = runtime_.share(runtime_.thisValue_);
  if (captured == 0)
    return result;
  for (size_t i = first; i < runtime_.bindingCount_; i++) {
    detail::Binding &binding = runtime_.bindings_[i];
    if ((binding.constant & kCaptureMark) == 0)
      continue;
    binding.constant &= static_cast<uint8_t>(~kCaptureMark);
    if (capture == nullptr)
      continue; // Out of memory: only take the marks back.
    const bool copied =
        binding.constant != 0 && !detail::isInternal(binding.value);
    if (!copied && detail::tagOf(binding.value) != detail::Tag::Cell) {
      const Value cell = runtime_.makeCell(binding.value);
      if (runtime_.isUndefined(cell)) {
        capture = nullptr;
        continue;
      }
      binding.value = cell;
    }
    capture->value = runtime_.share(binding.value);
    capture->name = {static_cast<uint32_t>(binding.name - source_),
                     binding.nameLength, binding.constant};
    capture++;
  }
  return runtime_.error_.message[0] == '\0' ? result : runtime_.undefined();
}

inline Parser::Expression Parser::arrowFunction(
    bool execute, const detail::ParameterSpan *parameters,
    size_t parameterCount, bool asyncBody) {
  NestingGuard nesting(*this);
  if (!nesting) {
    return {runtime_.undefined()};
  }
  Span body{token_.start, 0};
  uint16_t flags = detail::kArrowFunction;
  if (asyncBody)
    flags |= detail::kAsyncFunction;
  const bool outerAsyncBody = asyncBody_;
  asyncBody_ = asyncBody;
  if (token_.type == detail::TokenType::LeftBrace) {
    body = skipBody();
  } else {
    flags |= detail::kExpressionBody;
    assignment(false);
    body.end = token_.start;
  }
  asyncBody_ = outerAsyncBody;
  return {execute && runtime_.error_.message[0] == '\0'
              ? closure(body, parameters, parameterCount, flags, {})
              : runtime_.undefined()};
}

inline Parser::Expression Parser::parenthesizedArrow(bool execute,
                                                     bool asyncBody) {
  using T = detail::TokenType;
  detail::ParameterSpan parameters[kMaxParameters];
  expect(T::LeftParen, ErrorCode{62});
  const size_t count = parameterList(parameters, ErrorCode{62}, ErrorCode{62});
  expect(T::Arrow, ErrorCode{60});
  return arrowFunction(execute, parameters, count, asyncBody);
}

inline Parser::Expression Parser::asyncArrowFunction(bool execute) {
  using T = detail::TokenType;
  advance(); // async
  if (token_.newlineBefore) {
    syntax(ErrorCode{59});
    return {runtime_.undefined()};
  }
  if (!identifierToken(token_.type) || peekType() != T::Arrow)
    return parenthesizedArrow(execute, true);
  const detail::ParameterSpan parameter{token_.start,
                                        static_cast<uint16_t>(token_.length),
                                        detail::kPlainParameter};
  advance();
  expect(T::Arrow, ErrorCode{60});
  return arrowFunction(execute, &parameter, 1, true);
}

inline Parser::Expression
Parser::traditionalFunction(bool execute, uint16_t flags,
                            detail::ParameterSpan *parsedName) {
  NestingGuard nesting(*this);
  if (!nesting) {
    return {runtime_.undefined()};
  }
  advance(); // function
  detail::ParameterSpan name = {};
  if (identifierToken(token_.type) &&
      peekType() == detail::TokenType::LeftParen) {
    name = {token_.start, static_cast<uint16_t>(token_.length), 0};
    advance();
  }
  if (parsedName != nullptr)
    *parsedName = name;
  return functionTail(execute, flags, name);
}

// Parses the parameter list and body shared by functions and object methods.
inline Parser::Expression
Parser::functionTail(bool execute, uint16_t flags, detail::ParameterSpan name,
                     uint32_t home) {
  if (!expect(detail::TokenType::LeftParen, ErrorCode{50})) {
    return {runtime_.undefined()};
  }
  detail::ParameterSpan parameters[kMaxParameters];
  const size_t parameterCount =
      parameterList(parameters, ErrorCode{51}, ErrorCode{52});
  if (token_.type != detail::TokenType::LeftBrace) {
    syntax(ErrorCode{54});
    return {runtime_.undefined()};
  }
  const bool outerAsyncBody = asyncBody_;
  asyncBody_ = (flags & detail::kAsyncFunction) != 0;
  const Span body = skipBody();
  asyncBody_ = outerAsyncBody;
  return {execute && runtime_.error_.message[0] == '\0'
              ? closure(body, parameters, parameterCount, flags, name, home)
              : runtime_.undefined()};
}

inline Parser::Expression Parser::arrayLiteral(bool execute) {
  NestingGuard nesting(*this);
  if (!nesting) {
    return {runtime_.undefined()};
  }
  advance(); // [
  Value array = execute ? runtime_.makeArray() : runtime_.undefined();
  while (token_.type != detail::TokenType::RightBracket &&
         token_.type != detail::TokenType::End &&
         runtime_.error_.message[0] == '\0') {
    if (accept(detail::TokenType::Comma)) {
      if (execute) {
        runtime_.arrayPush(array, runtime_.undefined());
      }
      continue;
    }
    if (accept(detail::TokenType::Ellipsis)) {
      Expression spread = assignment(execute);
      if (execute) {
        const Value items = iterableItems(spread.value);
        size_t length = 0;
        runtime_.sequenceLength(items, &length);
        for (size_t i = 0;
             i < length && runtime_.error_.message[0] == '\0'; i++)
          runtime_.arrayPush(array, runtime_.sequenceAt(items, i));
      }
      if (!accept(detail::TokenType::Comma))
        break;
      continue;
    }
    Expression element = assignment(execute);
    if (execute) {
      runtime_.arrayPush(array, element.value);
    }
    if (!accept(detail::TokenType::Comma)) {
      break;
    }
  }
  expect(detail::TokenType::RightBracket, ErrorCode{55});
  return {array};
}

inline Parser::Expression Parser::objectLiteral(bool execute) {
  NestingGuard nesting(*this);
  if (!nesting) {
    return {runtime_.undefined()};
  }
  advance(); // {
  Value object = execute ? runtime_.makeObject() : runtime_.undefined();
  while (token_.type != detail::TokenType::RightBrace &&
         token_.type != detail::TokenType::End &&
         runtime_.error_.message[0] == '\0') {
    if (accept(detail::TokenType::Ellipsis)) {
      Expression spread = assignment(execute);
      if (execute)
        runtime_.copyObjectProperties(object, spread.value);
      if (!accept(detail::TokenType::Comma))
        break;
      continue;
    }
    const bool getter = modifier("get");
    const bool setter = !getter && modifier("set");
    const bool asyncMethod = modifier("async");
    if (getter || setter || asyncMethod)
      advance();
    PropertyKey key;
    if (!propertyKey(execute, key))
      break;

    if (getter || setter || asyncMethod ||
        token_.type == detail::TokenType::LeftParen) {
      const uint16_t flags = static_cast<uint16_t>(
          detail::kMethod | detail::kNoSelfName |
          (asyncMethod ? detail::kAsyncFunction : 0));
      const detail::ParameterSpan name =
          key.named ? detail::ParameterSpan{key.token.start,
                                            static_cast<uint16_t>(
                                                key.token.length),
                                            0}
                    : detail::ParameterSpan{};
      const uint32_t home = Runtime::offsetOf(object);
      const Value method = functionTail(execute, flags, name, home).value;
      if (execute && runtime_.error_.message[0] == '\0') {
        if (getter || setter)
          runtime_.defineAccessor(
              home, key.data, key.length,
              getter ? method : runtime_.undefined(),
              setter ? method : runtime_.undefined(), false);
        else
          runtime_.objectSet(object, key.data, key.length, method);
      }
    } else {
      Value value = runtime_.undefined();
      if (accept(detail::TokenType::Colon)) {
        value = assignment(execute).value;
      } else if (!key.named || !identifierToken(key.token.type)) {
        syntax(ErrorCode{56});
      } else if (execute) {
        const Runtime::NameRef name{source_ + key.token.start,
                                    static_cast<uint16_t>(key.token.length),
                                    sourceOffset_};
        const int binding = runtime_.findBinding(name);
        value = binding >= 0 ? readVariable(binding, key.token.start)
                             : runtime_.builtinGlobal(name);
        if (binding < 0 && runtime_.isUndefined(value))
          syntax(ErrorCode{57});
      }
      if (execute && runtime_.error_.message[0] == '\0')
        runtime_.objectSet(object, key.data, key.length, value);
    }
    if (!accept(detail::TokenType::Comma)) {
      break;
    }
  }
  expect(detail::TokenType::RightBrace, ErrorCode{49});
  return {object};
}

// Whether the current word qualifies the member that follows it, rather than
// naming one itself, as in `{get: 1}` or `{async() {}}`.
inline bool Parser::modifier(const char *word) const {
  using T = detail::TokenType;
  const size_t length = std::strlen(word);
  if (token_.length != length ||
      std::memcmp(source_ + token_.start, word, length) != 0)
    return false;
  const T next = peekType();
  return next == T::String || next == T::Number || next == T::LeftBracket ||
         propertyName(next);
}

inline bool Parser::propertyKey(bool execute, PropertyKey &key) {
  key.token = token_;
  Value text = runtime_.undefined();
  if (propertyName(token_.type)) {
    key.named = true;
    key.data = source_ + token_.start;
    key.length = token_.length;
    advance();
    return true;
  }
  if (accept(detail::TokenType::LeftBracket)) {
    text = assignment(execute).value;
    expect(detail::TokenType::RightBracket, ErrorCode{55});
  } else if (token_.type == detail::TokenType::String) {
    if (execute)
      text = stringLiteral(token_);
    advance();
  } else if (token_.type == detail::TokenType::Number) {
    if (execute)
      text = runtime_.number(token_.number);
    advance();
  } else {
    syntax(ErrorCode{56});
    return false;
  }
  if (execute && runtime_.error_.message[0] == '\0') {
    text = runtime_.toStringValue(text);
    const StringView view = runtime_.stringView(text);
    key.data = view.data;
    key.length = view.size;
  }
  return runtime_.error_.message[0] == '\0';
}

inline Value Parser::readVariable(int binding, uint32_t offset) {
  const Value value = runtime_.bindingValue(static_cast<size_t>(binding));
  if (!detail::isInternal(value))
    return value;
  runtime_.setError(detail::ErrorKind::ReferenceError, ErrorCode{248}, source_,
                    offset);
  return runtime_.undefined();
}

// `this`, `super` and class expressions.
[[gnu::noinline]] inline Value Parser::classValue(bool execute) {
  using T = detail::TokenType;
  if (token_.type == T::Class)
    return classDefinition(execute, false);
  Value result = runtime_.undefined();
  if (token_.type == T::This) {
    if (execute && detail::isInternal(runtime_.thisValue_))
      runtime_.setError(detail::ErrorKind::ReferenceError, ErrorCode{248},
                        source_, token_.start);
    else if (execute)
      result = runtime_.thisValue_;
    advance();
    return result;
  }
  const detail::FunctionPayload *function =
      execute && runtime_.callDepth_ != 0
          ? runtime_.functionPayload(detail::boxed(detail::Tag::Function,
                                                   runtime_.activeFunction_))
          : nullptr;
  if (execute && (function == nullptr || function->home == 0 ||
                  (function->flags & detail::kHasSuper) == 0))
    syntax(ErrorCode{251});
  else if (execute)
    result = detail::boxed(detail::Tag::Super, function->home);
  advance();
  if (token_.type != T::Dot && token_.type != T::LeftBracket &&
      token_.type != T::LeftParen)
    syntax(ErrorCode{251}); // The value itself must not escape.
  return result;
}

inline Parser::Expression Parser::primary(bool execute) {
  using T = detail::TokenType;
  Expression result;
  result.value = runtime_.undefined();
  const bool allowMissing = allowMissingIdentifier_;
  if (token_.type != T::LeftParen)
    allowMissingIdentifier_ = false;
  if (token_.type == T::Number) {
    result.value = execute ? runtime_.number(token_.number) : runtime_.undefined();
    advance();
    return result;
  }
  if (identifierToken(token_.type)) {
    const detail::Token nameToken = token_;
    advance();
    if (accept(T::Arrow)) {
      const detail::ParameterSpan parameter{
          nameToken.start, static_cast<uint16_t>(nameToken.length),
          detail::kPlainParameter};
      return arrowFunction(execute, &parameter, 1);
    }
    Runtime::NameRef name{source_ + nameToken.start,
                          static_cast<uint16_t>(nameToken.length),
                          sourceOffset_};
    const int binding = execute ? runtime_.findBinding(name) : -1;
    const bool argumentsName =
        nameToken.length == 9 &&
        std::memcmp(source_ + nameToken.start, "arguments", 9) == 0;
    if (execute) {
      if (functionBody_ && argumentsName &&
          (binding < 0 || static_cast<uint16_t>(binding) < runtime_.frameBase_)) {
        result.value = runtime_.makeArray(runtime_.callArgumentCount_);
        for (size_t i = 0;
             i < runtime_.callArgumentCount_ &&
             runtime_.error_.message[0] == '\0';
             i++) {
          runtime_.arrayPush(result.value, runtime_.callArguments_[i]);
        }
        if (runtime_.error_.message[0] == '\0' &&
            runtime_.defineBinding(name, result.value, false)) {
          const int argumentsBinding = runtime_.findBinding(name);
          if (argumentsBinding >= 0) {
            result.reference.kind = ReferenceKind::Binding;
            result.reference.binding =
                static_cast<uint16_t>(argumentsBinding);
          }
        }
      } else if (binding >= 0) {
        result.value = runtime_.bindings_[binding].value;
        if (detail::isInternal(result.value))
          result.value = readVariable(binding, nameToken.start);
        result.reference.kind = ReferenceKind::Binding;
        result.reference.binding = static_cast<uint16_t>(binding);
      } else {
        const bool exportsName = name.length == 7 &&
                                 std::memcmp(name.data, "exports", 7) == 0;
        detail::ModulePayload *module =
            exportsName ? runtime_.moduleForSource(sourceOffset_) : nullptr;
        if (module != nullptr) {
          result.value = module->exportsAlias;
          result.reference.kind = ReferenceKind::ModuleExportsAlias;
          result.reference.name = name;
        } else {
          result.value = runtime_.builtinGlobal(name);
        }
        if (module == nullptr && runtime_.isUndefined(result.value)) {
          if (!allowMissing) {
            runtime_.setError(detail::ErrorKind::ReferenceError,
                              ErrorCode{61}, source_, nameToken.start);
          }
        }
      }
    }
    return result;
  }
  if (token_.type == T::String) {
    const detail::Token stringToken = token_;
    result.value = execute ? stringLiteral(stringToken) : runtime_.undefined();
    advance();
    return result;
  }
  if (token_.type == T::Template) {
    const detail::Token templateToken = token_;
    result.value = templateLiteral(templateToken, execute);
    advance();
    return result;
  }
  // After `if (x)` it reads as a division, but no expression starts with one.
  if (token_.type == T::Regex || token_.type == T::Slash ||
      token_.type == T::SlashAssign) {
    const uint32_t begin = token_.start + 1U;
    const uint32_t close = detail::regexEnd(source_, begin, end_);
    uint32_t end = close;
    while (end < end_ && detail::Lexer::isIdentifierPart(source_[end]))
      end++;
    if (close == 0)
      syntax(ErrorCode{28});
    else if (execute)
      result.value = runtime_.makeRegex(
          runtime_.makeString(source_ + begin, close - 1U - begin),
          source_ + close, end - close);
    lexer_.seek(close == 0 ? end_ : end);
    advance();
    return result;
  }
  if (token_.type == T::True || token_.type == T::False) {
    result.value = execute ? runtime_.boolean(token_.type == T::True)
                           : runtime_.undefined();
    advance();
    return result;
  }
  if (token_.type == T::Null) {
    result.value = execute ? runtime_.null() : runtime_.undefined();
    advance();
    return result;
  }
  if (token_.type == T::Undefined) {
    advance();
    return result;
  }
  if (token_.type == T::LeftBracket) {
    return arrayLiteral(execute);
  }
  if (token_.type == T::LeftBrace) {
    return objectLiteral(execute);
  }
  if (token_.type == T::Function) {
    return traditionalFunction(execute, 0, nullptr);
  }
  if (token_.type == T::Async) {
    if (peekType() == T::Function) {
      advance();
      return traditionalFunction(execute, detail::kAsyncFunction, nullptr);
    }
    return asyncArrowFunction(execute);
  }
  if (token_.type == T::This || token_.type == T::Super ||
      token_.type == T::Class)
    return {classValue(execute)};
  if (token_.type == T::LeftParen) {
    detail::Lexer scan = lexer_;
    bool arrow = false;
    uint16_t depth = 1;
    while (depth > 0) {
      const detail::Token scanned = scan.next();
      if (scanned.type == T::End || scanned.type == T::Error)
        break;
      if (scanned.type == T::LeftParen || scanned.type == T::LeftBracket ||
          scanned.type == T::LeftBrace) {
        depth++;
      } else if (scanned.type == T::RightParen ||
                 scanned.type == T::RightBracket ||
                 scanned.type == T::RightBrace) {
        depth--;
        if (depth == 0) {
          arrow = scanned.type == T::RightParen &&
                  scan.next().type == T::Arrow;
        }
      }
    }
    if (arrow)
      return parenthesizedArrow(execute, false);
    NestingGuard nesting(*this);
    if (!nesting) {
      return result;
    }
    advance();
    result = sequence(execute);
    expect(T::RightParen, ErrorCode{53});
    result.reference = Reference{};
    return result;
  }
  syntax(ErrorCode{63});
  return result;
}

// Reads `.name` after the dot.
inline bool Parser::namedMember(Expression &result, bool run, ErrorCode code) {
  if (!propertyName(token_.type)) {
    syntax(code);
    return false;
  }
  const Value receiver = result.value;
  Reference &reference = result.reference;
  reference.kind = ReferenceKind::Property;
  reference.receiver = receiver;
  reference.name = {source_ + token_.start,
                    static_cast<uint16_t>(token_.length), sourceOffset_};
  reference.numeric = false;
  reference.privateName = source_[token_.start] == '#';
  advance();
  // A plain assignment must not run the getter.
  result.value = !run || token_.type == detail::TokenType::Assign
                     ? runtime_.undefined()
                 : reference.privateName
                     ? runtime_.getPrivate(receiver, reference.name)
                     : runtime_.getProperty(receiver, reference.name.data,
                                            reference.name.length);
  return true;
}

inline Parser::Expression Parser::postfix(bool execute,
                                          bool constructing) {
  using T = detail::TokenType;
  Expression result = primary(execute);
  bool optionalShortCircuit = false;
  while (runtime_.error_.message[0] == '\0') {
    switch (token_.type) {
    case T::OptionalChain:
    case T::Dot:
    case T::LeftBracket:
    case T::LeftParen:
    case T::Template:
    case T::PlusPlus:
    case T::MinusMinus:
      break;
    default:
      if (!constructing)
        return result; // Most values have no suffix.
    }
    if (accept(T::OptionalChain)) {
      const ValueType type = runtime_.typeOf(result.value);
      optionalShortCircuit = optionalShortCircuit ||
                             (execute && (type == ValueType::Null ||
                                          type == ValueType::Undefined));
      const bool run = execute && !optionalShortCircuit;
      if (token_.type == T::LeftBracket || token_.type == T::LeftParen)
        continue; // Handled below; a short circuit leaves it unexecuted.
      if (!namedMember(result, run, ErrorCode{65}))
        return result;
      continue;
    }
    if (accept(T::Dot)) {
      if (!namedMember(result, execute && !optionalShortCircuit,
                       ErrorCode{66}))
        return result;
      continue;
    }
    if (accept(T::LeftBracket)) {
      const bool run = execute && !optionalShortCircuit;
      Expression keyExpression = sequence(run);
      expect(T::RightBracket, ErrorCode{55});
      const Value receiver = result.value;
      Value propertyValue = runtime_.undefined();
      Runtime::NameRef name;
      int64_t index = 0;
      bool numeric = false;
      if (run &&
          runtime_.resolveIndex(receiver, keyExpression.value, &name, &index,
                                &numeric) &&
          token_.type != T::Assign)
        propertyValue = runtime_.readIndex(receiver, name, index, numeric);
      result.value = propertyValue;
      result.reference.kind = ReferenceKind::Property;
      result.reference.receiver = receiver;
      result.reference.name = name;
      result.reference.index = index;
      result.reference.numeric = numeric;
      result.reference.privateName = false;
      continue;
    }
    if (token_.type == T::LeftParen || token_.type == T::Template ||
        constructing) {
      // `new Name` without parentheses still calls the constructor.
      const bool parenthesized = token_.type == T::LeftParen;
      const bool tagged = token_.type == T::Template;
      const bool construct = constructing && !tagged;
      constructing = constructing && tagged;
      const size_t callOffset = token_.start;
      if (parenthesized)
        advance();
      Value arguments[kMaxArguments];
      size_t count = 0;
      Runtime::PinScope pins(runtime_);
      pins.add(result.reference.receiver);
      if (tagged) {
        templateLiteral(token_, execute && !optionalShortCircuit, arguments,
                        &count);
        advance();
      } else if (parenthesized && token_.type != T::RightParen) {
        do {
          const bool run = execute && !optionalShortCircuit;
          const bool spread = accept(T::Ellipsis);
          Expression argument = assignment(run);
          if (run) {
            if (spread) {
              if (!appendSpread(argument.value, arguments, count,
                                kMaxArguments))
                break;
            } else {
              if (count >= runtime_.options_.maxCallArguments ||
                  count >= kMaxArguments) {
                syntax(ErrorCode{64});
                break;
              }
              arguments[count++] = argument.value;
              pins.add(argument.value);
            }
          }
        } while (accept(T::Comma));
      }
      if (parenthesized)
        expect(T::RightParen, ErrorCode{53});
      if (execute && !optionalShortCircuit &&
          runtime_.error_.message[0] == '\0') {
        Value receiver = result.reference.kind == ReferenceKind::Property
                             ? result.reference.receiver
                             : runtime_.undefined();
        if (detail::tagOf(receiver) == detail::Tag::Super)
          receiver = runtime_.thisValue_;
        result.value =
            detail::tagOf(result.value) == detail::Tag::Super
                ? runtime_.superCall(arguments, count)
            : construct
                ? runtime_.constructValue(result.value, arguments, count)
                : runtime_.callValue(result.value, receiver, arguments, count);
        if (runtime_.error_.message[0] != '\0' &&
            runtime_.error_.line == 0) {
          runtime_.setErrorLocation(source_, callOffset);
        }
      } else {
        result.value = runtime_.undefined();
      }
      result.reference = Reference{};
      continue;
    }
    if ((token_.type == T::PlusPlus || token_.type == T::MinusMinus) &&
        !token_.newlineBefore) {
      const T operation = token_.type;
      advance();
      if (execute && !optionalShortCircuit) {
        const Value old = result.value;
        const double next = runtime_.toNumber(old) +
                            (operation == T::PlusPlus ? 1.0 : -1.0);
        store(result.reference, runtime_.number(next));
        result.value = old;
        result.reference = Reference{};
      }
      continue;
    }
    break;
  }
  return result;
}

inline Parser::Expression Parser::unary(bool execute) {
  using T = detail::TokenType;
  const T operation = token_.type;
  const bool constructing = operation == T::New;
  if (constructing)
    advance();
  if (operation == T::Await) {
    if (!asyncBody_) {
      syntax(ErrorCode{67});
      return {runtime_.undefined()};
    }
    advance();
    Expression value = unary(execute);
    value.value = execute ? runtime_.awaitValue(value.value)
                          : runtime_.undefined();
    value.reference = Reference{};
    return value;
  }
  if (operation == T::Bang || operation == T::Tilde || operation == T::Plus ||
      operation == T::Minus || operation == T::Typeof ||
      operation == T::Delete || operation == T::Void ||
      operation == T::PlusPlus || operation == T::MinusMinus) {
    NestingGuard nesting(*this);
    if (!nesting) {
      return {runtime_.undefined()};
    }
    advance();
    const bool savedAllowMissing = allowMissingIdentifier_;
    if (operation == T::Typeof || operation == T::Delete)
      allowMissingIdentifier_ = true;
    Expression operand = unary(execute);
    allowMissingIdentifier_ = savedAllowMissing;
    if (!execute) {
      return {runtime_.undefined()};
    }
    if (operation == T::PlusPlus || operation == T::MinusMinus) {
      const double next = runtime_.toNumber(operand.value) +
                          (operation == T::PlusPlus ? 1.0 : -1.0);
      operand.value = runtime_.number(next);
      store(operand.reference, operand.value);
      operand.reference = Reference{};
      return operand;
    }
    if (operation == T::Delete) {
      if (operand.reference.kind == ReferenceKind::Property) {
        return {runtime_.boolean(runtime_.deleteIndex(
            operand.reference.receiver, operand.reference.name,
            operand.reference.index, operand.reference.numeric))};
      }
      return {runtime_.boolean(operand.reference.kind == ReferenceKind::None)};
    }
    if (operation == T::Void)
      return {runtime_.undefined()};
    if (operation == T::Bang)
      return {runtime_.boolean(!runtime_.isTruthy(operand.value))};
    if (operation == T::Tilde)
      return {runtime_.number(
          static_cast<double>(~detail::toInt32(runtime_.toNumber(
              operand.value))))};
    if (operation == T::Plus)
      return {runtime_.number(runtime_.toNumber(operand.value))};
    if (operation == T::Minus)
      return {runtime_.number(-runtime_.toNumber(operand.value))};
    const char *typeName = "undefined";
    switch (runtime_.typeOf(operand.value)) {
    case ValueType::Boolean:
      typeName = "boolean";
      break;
    case ValueType::Number:
      typeName = "number";
      break;
    case ValueType::String:
      typeName = Runtime::isSymbol(runtime_.stringView(operand.value))
                     ? "symbol"
                     : "string";
      break;
    case ValueType::Function:
      typeName = "function";
      break;
    case ValueType::Null:
    case ValueType::Object:
    case ValueType::Array:
    case ValueType::Set:
    case ValueType::Promise:
      typeName = runtime_.isCallable(operand.value) ? "function" : "object";
      break;
    default:
      break;
    }
    return {runtime_.makeString(typeName)};
  }
  return postfix(execute, constructing);
}

inline Parser::Expression
Parser::binary(bool execute, BinaryPrecedence minimumPrecedence) {
  using T = detail::TokenType;
  const auto precedence = [](T operation) -> BinaryPrecedence {
    switch (operation) {
    case T::LogicalOr:
      return BinaryPrecedence::LogicalOr;
    case T::Nullish:
      return BinaryPrecedence::Nullish;
    case T::LogicalAnd:
      return BinaryPrecedence::LogicalAnd;
    case T::Or:
      return BinaryPrecedence::BitwiseOr;
    case T::Xor:
      return BinaryPrecedence::BitwiseXor;
    case T::And:
      return BinaryPrecedence::BitwiseAnd;
    case T::Equal:
    case T::NotEqual:
    case T::StrictEqual:
    case T::StrictNotEqual:
      return BinaryPrecedence::Equality;
    case T::Less:
    case T::LessEqual:
    case T::Greater:
    case T::GreaterEqual:
    case T::In:
    case T::Instanceof:
      return BinaryPrecedence::Relational;
    case T::ShiftLeft:
    case T::ShiftRight:
    case T::ShiftRightUnsigned:
      return BinaryPrecedence::Shift;
    case T::Plus:
    case T::Minus:
      return BinaryPrecedence::Additive;
    case T::Star:
    case T::Slash:
    case T::Percent:
      return BinaryPrecedence::Multiplicative;
    case T::Power:
      return BinaryPrecedence::Power;
    default:
      return BinaryPrecedence::None;
    }
  };

  Expression result = unary(execute);
  while (runtime_.error_.message[0] == '\0') {
    const T operation = token_.type;
    const BinaryPrecedence operationPrecedence = precedence(operation);
    if (operationPrecedence < minimumPrecedence) {
      break;
    }
    advance();
    NestingGuard nesting(*this);
    if (!nesting) {
      return {runtime_.undefined()};
    }

    bool runRight = execute;
    if (operation == T::LogicalAnd) {
      runRight = execute && runtime_.isTruthy(result.value);
    } else if (operation == T::LogicalOr) {
      runRight = execute && !runtime_.isTruthy(result.value);
    } else if (operation == T::Nullish) {
      const ValueType type = runtime_.typeOf(result.value);
      runRight = execute &&
                 (type == ValueType::Null || type == ValueType::Undefined);
    }

    const BinaryPrecedence rightPrecedence =
        operation == T::Power
            ? operationPrecedence
            : static_cast<BinaryPrecedence>(
                  static_cast<uint8_t>(operationPrecedence) + 1U);
    Runtime::PinScope pins(runtime_);
    if (runRight)
      pins.add(result.value);
    const Expression right = binary(runRight, rightPrecedence);
    if (operation == T::LogicalAnd || operation == T::LogicalOr ||
        operation == T::Nullish) {
      if (runRight) {
        result.value = right.value;
      }
    } else {
      result.value =
          applyBinary(operation, result.value, right.value, execute);
    }
    result.reference = Reference{};
  }
  return result;
}

inline Parser::Expression Parser::conditional(bool execute) {
  Expression condition = binary(execute);
  if (!accept(detail::TokenType::Question)) {
    return condition;
  }
  NestingGuard nesting(*this);
  if (!nesting) {
    return {runtime_.undefined()};
  }
  const bool truth = execute && runtime_.isTruthy(condition.value);
  Expression yes = assignment(truth);
  expect(detail::TokenType::Colon, ErrorCode{58});
  Expression no = assignment(execute && !truth);
  Expression result = truth ? yes : no;
  result.reference = Reference{};
  return result;
}

inline bool Parser::store(const Reference &reference, Value value) {
  if (reference.kind == ReferenceKind::Binding) {
    return runtime_.assignBinding(reference.binding, value);
  }
  if (reference.kind == ReferenceKind::Property) {
    if (reference.privateName)
      return runtime_.setPrivate(reference.receiver, reference.name, value);
    return runtime_.setIndex(reference.receiver, reference.name,
                             reference.index, reference.numeric, value);
  }
  if (reference.kind == ReferenceKind::ModuleExportsAlias) {
    return runtime_.assignModuleExportsAlias(reference.name.owner, value);
  }
  syntax(ErrorCode{68});
  return false;
}

// The right side of `+=` may have moved the old string to another variable.
inline bool Parser::holds(const Reference &reference, Value value) {
  Value current = runtime_.undefined();
  if (reference.kind == ReferenceKind::Binding) {
    current = runtime_.bindingValue(reference.binding);
  } else if (reference.kind == ReferenceKind::Property) {
    current = reference.privateName
                  ? runtime_.getPrivate(reference.receiver, reference.name)
              : reference.numeric
                  ? runtime_.arrayAt(reference.receiver,
                                     static_cast<size_t>(reference.index))
                  : runtime_.getProperty(reference.receiver,
                                         reference.name.data,
                                         reference.name.length);
  }
  return current.bits == value.bits;
}

inline bool Parser::patternAssignmentAhead() const {
  using T = detail::TokenType;
  if (token_.type != T::LeftBracket && token_.type != T::LeftBrace)
    return false;
  const T closing = token_.type == T::LeftBracket ? T::RightBracket
                                                   : T::RightBrace;
  detail::Lexer scan = lexer_;
  uint16_t depth = 1;
  while (depth > 0) {
    const detail::Token next = scan.next();
    if (next.type == T::End || next.type == T::Error)
      return false;
    if (next.type == T::LeftBracket || next.type == T::LeftBrace ||
        next.type == T::LeftParen) {
      depth++;
    } else if (next.type == T::RightBracket || next.type == T::RightBrace ||
               next.type == T::RightParen) {
      depth--;
      if (depth == 0 && next.type != closing)
        return false;
    }
  }
  return scan.next().type == T::Assign;
}

inline bool Parser::patternLeaf(Value value, PatternMode mode, bool execute) {
  using T = detail::TokenType;
  const bool declaration = declares(mode);
  detail::Token name;
  Expression target;
  if (declaration) {
    if (!identifierToken(token_.type)) {
      syntax(ErrorCode{73});
      return false;
    }
    name = token_;
    advance();
  } else {
    target = conditional(execute);
  }

  if (accept(T::Assign)) {
    const bool useDefault = execute && runtime_.isUndefined(value);
    Expression fallback = assignment(useDefault);
    if (useDefault)
      value = fallback.value;
  }
  if (mode >= PatternMode::HoistVariable && mode <= PatternMode::HoistConst)
    return declareName(name, value, mode);
  if (!execute || runtime_.error_.message[0] != '\0')
    return runtime_.error_.message[0] == '\0';
  return declaration ? declareName(name, value, mode)
                     : store(target.reference, value);
}

inline bool Parser::declareName(const detail::Token &name, Value value,
                                PatternMode mode) {
  const Runtime::NameRef reference{source_ + name.start,
                                   static_cast<uint16_t>(name.length),
                                   sourceOffset_};
  switch (mode) {
  case PatternMode::Declare:
  case PatternMode::DeclareConst:
    return runtime_.defineBinding(reference, value,
                                  mode == PatternMode::DeclareConst);
  case PatternMode::DeclareVariable:
    return runtime_.defineVariable(reference, &value);
  default:
    hoistName({name.start, name.start + name.length}, mode,
              detail::boxed(detail::Tag::Uninitialized));
    return runtime_.error_.message[0] == '\0';
  }
}

inline bool Parser::pattern(Value value, PatternMode mode, bool execute) {
  using T = detail::TokenType;
  NestingGuard nesting(*this);
  if (!nesting)
    return false;

  if (token_.type == T::LeftBracket) {
    if (execute)
      value = iterableItems(value);
    if (runtime_.error_.message[0] != '\0')
      return false;
    advance();
    size_t index = 0;
    size_t length = 0;
    runtime_.sequenceLength(value, &length);
    while (token_.type != T::RightBracket && token_.type != T::End &&
           runtime_.error_.message[0] == '\0') {
      if (accept(T::Comma)) {
        index++;
        continue;
      }
      if (accept(T::Ellipsis)) {
        Value rest = execute ? runtime_.makeArray() : runtime_.undefined();
        for (size_t i = index;
             i < length && runtime_.error_.message[0] == '\0'; i++)
          runtime_.arrayPush(rest, runtime_.sequenceAt(value, i));
        patternLeaf(rest, mode, execute);
        if (token_.type != T::RightBracket)
          syntax(ErrorCode{227});
        break;
      }
      Value element = runtime_.undefined();
      if (index < length)
        element = runtime_.sequenceAt(value, index);
      if (!patternItem(element, mode, execute))
        break;
      index++;
      if (!accept(T::Comma))
        break;
    }
    expect(T::RightBracket, ErrorCode{55});
    return runtime_.error_.message[0] == '\0';
  }

  if (token_.type == T::LeftBrace) {
    const ValueType sourceType = runtime_.typeOf(value);
    if (execute && (sourceType == ValueType::Null ||
                    sourceType == ValueType::Undefined)) {
      runtime_.setError(detail::ErrorKind::TypeError,
                        ErrorCode{223}, source_, token_.start);
      return false;
    }
    detail::Lexer restScan = lexer_;
    uint16_t restDepth = 1;
    bool hasRest = false;
    while (restDepth > 0) {
      const detail::Token scanned = restScan.next();
      if (scanned.type == T::End || scanned.type == T::Error)
        break;
      if (restDepth == 1 && scanned.type == T::Ellipsis) {
        hasRest = true;
        break;
      }
      if (scanned.type == T::LeftBrace || scanned.type == T::LeftBracket ||
          scanned.type == T::LeftParen) {
        restDepth++;
      } else if (scanned.type == T::RightBrace ||
                 scanned.type == T::RightBracket ||
                 scanned.type == T::RightParen) {
        restDepth--;
      }
    }
    Value rest = runtime_.undefined();
    if (execute && hasRest) {
      rest = runtime_.makeObject();
      runtime_.copyObjectProperties(rest, value);
    }
    advance();
    while (token_.type != T::RightBrace && token_.type != T::End &&
           runtime_.error_.message[0] == '\0') {
      if (accept(T::Ellipsis)) {
        patternLeaf(rest, mode, execute);
        if (token_.type != T::RightBrace)
          syntax(ErrorCode{227});
        break;
      }
      const detail::Token keyToken = token_;
      const char *key = nullptr;
      size_t keyLength = 0;
      char numericKey[32] = {};
      Value allocatedKey = runtime_.undefined();
      const bool identifierKey = identifierToken(token_.type);
      if (propertyName(token_.type)) {
        key = source_ + token_.start;
        keyLength = token_.length;
      } else if (token_.type == T::String) {
        if (execute) {
          allocatedKey = stringLiteral(token_);
          const StringView text = runtime_.stringView(allocatedKey);
          key = text.data;
          keyLength = text.size;
        }
      } else if (token_.type == T::Number) {
        if (execute) {
          const int length = std::snprintf(numericKey, sizeof(numericKey),
                                           "%.15g", token_.number);
          key = numericKey;
          keyLength = length > 0 ? static_cast<size_t>(length) : 0;
        }
      } else if (accept(T::LeftBracket)) {
        const Value computed = assignment(execute).value;
        if (token_.type != T::RightBracket)
          syntax(ErrorCode{55});
        if (runtime_.error_.message[0] != '\0')
          return false;
        if (execute) {
          allocatedKey = runtime_.toStringValue(computed);
          const StringView text = runtime_.stringView(allocatedKey);
          key = text.data;
          keyLength = text.size;
        }
      } else {
        syntax(ErrorCode{56});
        return false;
      }
      advance();
      Value property =
          !execute ? runtime_.undefined()
          : runtime_.isUndefined(allocatedKey)
              ? runtime_.getProperty(value, key, keyLength)
              : runtime_.getFrom(value, allocatedKey, value);
      if (execute && hasRest)
        runtime_.deleteProperty(rest, key, keyLength);
      if (accept(T::Colon)) {
        if (!patternItem(property, mode, execute))
          return false;
      } else {
        if (!identifierKey) {
          syntax(ErrorCode{58});
          return false;
        }
        if (accept(T::Assign)) {
          const bool useDefault = execute && runtime_.isUndefined(property);
          Expression fallback = assignment(useDefault);
          if (useDefault)
            property = fallback.value;
        }
        const bool hoisting = mode >= PatternMode::HoistVariable &&
                              mode <= PatternMode::HoistConst;
        if ((execute || hoisting) && runtime_.error_.message[0] == '\0') {
          const Runtime::NameRef name{
              source_ + keyToken.start,
              static_cast<uint16_t>(keyToken.length), sourceOffset_};
          if (declares(mode)) {
            declareName(keyToken, property, mode);
          } else if (mode == PatternMode::Assign) {
            const int binding = runtime_.findBinding(name);
            if (binding < 0) {
              runtime_.setError(detail::ErrorKind::ReferenceError,
                                ErrorCode{61}, source_, keyToken.start);
            } else {
              runtime_.assignBinding(static_cast<size_t>(binding), property);
            }
          }
        }
      }
      if (!accept(T::Comma))
        break;
    }
    expect(T::RightBrace, ErrorCode{49});
    return runtime_.error_.message[0] == '\0';
  }

  return patternLeaf(value, mode, execute);
}

// A parameter or a part of a pattern, which may be a pattern with a default.
inline bool Parser::patternItem(Value value, PatternMode mode, bool execute) {
  using T = detail::TokenType;
  if (token_.type != T::LeftBracket && token_.type != T::LeftBrace)
    return patternLeaf(value, mode, execute);
  // The default follows the pattern but has to be known first.
  const bool missing = execute && runtime_.isUndefined(value);
  const uint32_t begin = token_.start;
  if (!pattern(value, missing ? PatternMode::Validate : mode,
               execute && !missing))
    return false;
  const uint32_t end = token_.start;
  if (accept(T::Assign))
    value = assignment(missing).value;
  return runtime_.error_.message[0] == '\0' &&
         (!missing || applyPatternSpan({begin, end}, value, mode));
}

inline bool Parser::applyPatternSpan(Span span, Value value, PatternMode mode) {
  Parser nested(runtime_, sourceOffset_, span.begin, span.end, functionBody_,
                loopBody_, asyncBody_);
  if (!nested.pattern(value, mode, true))
    return false;
  if (nested.token_.type != detail::TokenType::End &&
      runtime_.error_.message[0] == '\0') {
    nested.syntax(ErrorCode{77});
  }
  return runtime_.error_.message[0] == '\0';
}

inline Parser::Expression Parser::destructuringAssignment(bool execute) {
  // Reparse the compact source span after evaluating the RHS once. This keeps
  // swaps correct without retaining an AST or a temporary pattern array.
  const uint32_t begin = token_.start;
  if (!pattern(runtime_.undefined(), PatternMode::Validate, false))
    return {runtime_.undefined()};
  const Span span{begin, token_.start};
  expect(detail::TokenType::Assign, ErrorCode{73});
  Expression right = assignment(execute);
  if (execute && runtime_.error_.message[0] == '\0')
    applyPatternSpan(span, right.value, PatternMode::Assign);
  right.reference = Reference{};
  return right;
}

inline Parser::Expression Parser::assignment(bool execute) {
  using T = detail::TokenType;
  if ((token_.type == T::LeftBracket || token_.type == T::LeftBrace) &&
      patternAssignmentAhead()) {
    return destructuringAssignment(execute);
  }
  Expression left = conditional(execute);
  const T operation = token_.type;
  if (operation < T::Assign || operation > T::NullishAssign) {
    return left;
  }
  NestingGuard nesting(*this);
  if (!nesting) {
    return {runtime_.undefined()};
  }
  advance();
  const ValueType leftType = runtime_.typeOf(left.value);
  // `??=`, `||=` and `&&=` evaluate and store the right side only when needed.
  const bool conditionalAssignment = operation >= T::LogicalAndAssign;
  bool assignRight = execute;
  if (execute && operation == T::NullishAssign)
    assignRight = leftType == ValueType::Null ||
                  leftType == ValueType::Undefined;
  else if (execute && conditionalAssignment)
    assignRight = runtime_.isTruthy(left.value) ==
                  (operation == T::LogicalAndAssign);
  Expression right;
  {
    Runtime::PinScope pins(runtime_);
    if (assignRight && operation != T::Assign)
      pins.add(left.value);
    right = assignment(assignRight);
  }
  if (!execute) {
    return {runtime_.undefined()};
  }
  if (!assignRight) {
    left.reference = Reference{};
    return left;
  }
  Value value = right.value;
  bool appended = false;
  if (operation != T::Assign && !conditionalAssignment) {
    T binary = T::Plus;
    if (operation == T::MinusAssign)
      binary = T::Minus;
    else if (operation == T::StarAssign)
      binary = T::Star;
    else if (operation == T::SlashAssign)
      binary = T::Slash;
    else if (operation == T::PercentAssign)
      binary = T::Percent;
    else if (operation == T::PowerAssign)
      binary = T::Power;
    else if (operation == T::AndAssign)
      binary = T::And;
    else if (operation == T::OrAssign)
      binary = T::Or;
    else if (operation == T::XorAssign)
      binary = T::Xor;
    else if (operation == T::ShiftLeftAssign)
      binary = T::ShiftLeft;
    else if (operation == T::ShiftRightAssign)
      binary = T::ShiftRight;
    else if (operation == T::ShiftRightUnsignedAssign)
      binary = T::ShiftRightUnsigned;
    const bool nestedDelimiter =
        token_.type == T::RightParen || token_.type == T::RightBracket ||
        token_.type == T::Comma || token_.type == T::Colon;
    const bool standaloneAssignment = token_.type == T::Semicolon ||
                                      token_.type == T::RightBrace ||
                                      token_.type == T::End ||
                                      (token_.newlineBefore && !nestedDelimiter);
    appended = operation == T::PlusAssign && standaloneAssignment &&
               leftType == ValueType::String &&
               holds(left.reference, left.value) &&
               runtime_.appendStringAssignment(left.value, right.value, &value);
    if (!appended)
      value = applyBinary(binary, left.value, right.value, true);
  }
  if (store(left.reference, value) && appended)
    runtime_.claimString(value);
  return {value};
}

inline Parser::Expression Parser::sequence(bool execute) {
  Expression result = assignment(execute);
  while (accept(detail::TokenType::Comma)) {
    result = assignment(execute);
    result.reference = Reference{};
  }
  return result;
}

inline Value Parser::applyBinary(detail::TokenType operation, Value left,
                                 Value right, bool execute) {
  using T = detail::TokenType;
  if (!execute) {
    return runtime_.undefined();
  }
  if (operation == T::Plus &&
      (runtime_.isString(left) || runtime_.isString(right))) {
    return runtime_.concatenate(left, right);
  }
  if (operation == T::StrictEqual || operation == T::StrictNotEqual) {
    const bool equal = runtime_.strictEqual(left, right);
    return runtime_.boolean(operation == T::StrictEqual ? equal : !equal);
  }
  if (operation == T::Equal || operation == T::NotEqual) {
    bool equal = runtime_.strictEqual(left, right);
    const ValueType a = runtime_.typeOf(left);
    const ValueType b = runtime_.typeOf(right);
    if (!equal && a != b) {
      // null and undefined equal each other and nothing else.
      const bool leftMissing =
          a == ValueType::Null || a == ValueType::Undefined;
      const bool rightMissing =
          b == ValueType::Null || b == ValueType::Undefined;
      if (leftMissing || rightMissing) {
        equal = leftMissing && rightMissing;
      } else {
        const double x = runtime_.toNumber(left);
        const double y = runtime_.toNumber(right);
        equal = !std::isnan(x) && !std::isnan(y) && x == y;
      }
    }
    return runtime_.boolean(operation == T::Equal ? equal : !equal);
  }
  if (operation == T::In)
    return runtime_.boolean(runtime_.hasIndex(right, left));
  if (operation == T::Instanceof) {
    const bool matches = runtime_.instanceOf(left, right);
    if (runtime_.error_.message[0] != '\0')
      runtime_.setErrorLocation(source_, token_.start);
    return runtime_.boolean(matches);
  }
  if (operation == T::Less || operation == T::LessEqual ||
      operation == T::Greater || operation == T::GreaterEqual) {
    if (!runtime_.isString(left) || !runtime_.isString(right)) {
      // Compared as doubles, so that NaN answers false to all of them.
      const double x = runtime_.toNumber(left);
      const double y = runtime_.toNumber(right);
      return runtime_.boolean(operation == T::Less           ? x < y
                              : operation == T::LessEqual    ? x <= y
                              : operation == T::Greater      ? x > y
                                                             : x >= y);
    }
    const int compared = runtime_.compare(left, right);
    bool answer = operation == T::Less      ? compared < 0
                  : operation == T::LessEqual  ? compared <= 0
                  : operation == T::Greater    ? compared > 0
                                               : compared >= 0;
    return runtime_.boolean(answer);
  }
  if (operation == T::Plus &&
      (runtime_.isObjectLike(left) || runtime_.isObjectLike(right)))
    return runtime_.concatenate(left, right);
  const double a = runtime_.toNumber(left);
  const double b = runtime_.toNumber(right);
  switch (operation) {
  case T::Plus:
    return runtime_.number(a + b);
  case T::Minus:
    return runtime_.number(a - b);
  case T::Star:
    return runtime_.number(a * b);
  case T::Slash:
    return runtime_.number(a / b);
  case T::Percent:
    return runtime_.number(std::fmod(a, b));
  case T::Power:
    return runtime_.number(std::pow(a, b));
  case T::And:
    return runtime_.number(
        static_cast<double>(detail::toInt32(a) & detail::toInt32(b)));
  case T::Or:
    return runtime_.number(
        static_cast<double>(detail::toInt32(a) | detail::toInt32(b)));
  case T::Xor:
    return runtime_.number(
        static_cast<double>(detail::toInt32(a) ^ detail::toInt32(b)));
  case T::ShiftLeft:
    return runtime_.number(static_cast<double>(detail::toInt32(
        static_cast<double>(detail::toUint32(a) <<
                            (detail::toUint32(b) & 31U)))));
  case T::ShiftRight:
    return runtime_.number(static_cast<double>(
        detail::toInt32(a) >> (detail::toUint32(b) & 31U)));
  case T::ShiftRightUnsigned:
    return runtime_.number(static_cast<double>(
        detail::toUint32(a) >> (detail::toUint32(b) & 31U)));
  default:
    syntax(ErrorCode{69});
    return runtime_.undefined();
  }
}

inline Parser::Flow Parser::program(bool execute) {
  Flow result{FlowKind::Normal, runtime_.undefined()};
  while (token_.type != detail::TokenType::End &&
         runtime_.error_.message[0] == '\0') {
    if (accept(detail::TokenType::Semicolon)) {
      continue;
    }
    Flow next = statement(execute);
    if (execute) {
      result.value = next.value;
    }
    if (next.kind != FlowKind::Normal) {
      return next;
    }
  }
  return result;
}

inline Parser::Flow Parser::statement(bool execute) {
  using T = detail::TokenType;
  NestingGuard nesting(*this);
  if (!nesting) {
    return {FlowKind::Normal, runtime_.undefined()};
  }
  if (token_.type == T::Semicolon) {
    advance();
    return {FlowKind::Normal, runtime_.undefined()};
  }
  switch (token_.type) {
  case T::LeftBrace:
    return block(execute);
  case T::Let:
  case T::Var:
  case T::Const:
    return declaration(execute);
  case T::Function:
    return functionDeclaration(execute, false);
  case T::Class:
    return classDeclaration(execute);
  case T::Import:
    return importStatement(execute);
  case T::Export:
    return exportStatement(execute);
  case T::Async:
    if (peekType() == T::Function)
      return functionDeclaration(execute, true);
    {
      Expression value = sequence(execute);
      terminator();
      return {FlowKind::Normal, value.value};
    }
  case T::If:
    return ifStatement(execute);
  case T::While:
    return whileStatement(execute);
  case T::Do:
    return doWhileStatement(execute);
  case T::For:
    return forStatement(execute);
  case T::Switch:
    return switchStatement(execute);
  case T::Return:
    return returnStatement(execute);
  case T::Try:
    return tryStatement(execute);
  case T::Throw:
    return throwStatement(execute);
  case T::Break:
  case T::Continue: {
    const bool leaves = token_.type == T::Break;
    uint32_t label = 0;
    advance();
    if (!token_.newlineBefore && identifierToken(token_.type)) {
      label = token_.start;
      advance();
    }
    terminator();
    if (!execute)
      return {FlowKind::Normal, runtime_.undefined()};
    if (label == 0 && !loopBody_ && !(leaves && switchBody_)) {
      syntax(leaves ? ErrorCode{70} : ErrorCode{71});
      return {FlowKind::Normal, runtime_.undefined()};
    }
    return {leaves ? FlowKind::Break : FlowKind::Continue, runtime_.undefined(),
            label};
  }
  default: {
    const uint32_t name = token_.start;
    uint32_t after = name + token_.length;
    while (source_[after] == ' ')
      after++;
    if (source_[after] == ':' && identifierToken(token_.type)) {
      advance();
      advance();
      label_ = name + 1U; // For the loop that follows.
      const Flow flow = statement(execute);
      label_ = 0;
      return flow.kind == FlowKind::Break && sameLabel(flow.label, name + 1U)
                 ? Flow{FlowKind::Normal, runtime_.undefined()}
                 : flow;
    }
    Expression value = sequence(execute);
    terminator();
    return {FlowKind::Normal, value.value};
  }
  }
}

// `own` is one more than the position, so that 0 means none.
inline bool Parser::sameLabel(uint32_t used, uint32_t own) const {
  if (used == 0 || own == 0)
    return false;
  const char *a = source_ + used;
  const char *b = source_ + own - 1U;
  for (; detail::Lexer::isIdentifierPart(*a) && *a == *b; a++)
    b++;
  return !detail::Lexer::isIdentifierPart(*a) &&
         !detail::Lexer::isIdentifierPart(*b);
}

// Whether a pass was the last one of a loop. `result` gets what goes on beyond
// the loop: a return, or a label of something around it.
inline bool Parser::endsLoop(const Flow &flow, uint32_t label, Flow &result) {
  if (flow.kind == FlowKind::Normal ||
      (flow.kind == FlowKind::Continue &&
       (flow.label == 0 || sameLabel(flow.label, label))))
    return false;
  if (flow.kind != FlowKind::Break || flow.label != 0)
    result = flow;
  return true;
}

inline detail::SkipSpan *Parser::skipSpan(uint32_t begin) const {
  if (runtime_.skipSpans_ == nullptr)
    return nullptr;
  const uint32_t hash = (sourceOffset_ ^ begin) * UINT32_C(2654435761);
  return &runtime_.skipSpans_[(hash >> 16U) & runtime_.skipSpanMask_];
}

// Heap offsets are multiples of 8, which leaves the flags their three bits.
inline detail::SkipSpan *Parser::knownBlock(uint32_t begin) const {
  detail::SkipSpan *span = skipSpan(begin);
  return span != nullptr && span->begin == begin &&
                 (span->source & ~uint32_t{detail::kSkipFlags}) == sourceOffset_
             ? span
             : nullptr;
}

// Moves to the closing brace of the block opened at begin, if it is known.
inline bool Parser::jumpToBlockEnd(uint32_t begin) {
  const detail::SkipSpan *span = knownBlock(begin);
  if (span == nullptr || span->end == 0 || span->end >= end_)
    return false;
  if (token_.start < span->end) {
    lexer_.seek(span->end);
    advance();
  }
  return true;
}

inline void Parser::rememberBlockEnd(uint32_t begin) {
  if (token_.type != detail::TokenType::RightBrace ||
      runtime_.error_.message[0] != '\0')
    return;
  if (detail::SkipSpan *known = knownBlock(begin))
    known->end = token_.start; // Keeps the flags.
  else if (detail::SkipSpan *span = skipSpan(begin))
    *span = {sourceOffset_, begin, token_.start};
}

// Steps over the remaining statements of the block opened at begin. They are
// parsed the first time, so syntax errors in them are still reported.
inline void Parser::skipStatements(uint32_t begin) {
  if (jumpToBlockEnd(begin))
    return;
  while (token_.type != detail::TokenType::RightBrace &&
         token_.type != detail::TokenType::End &&
         runtime_.error_.message[0] == '\0') {
    statement(false);
  }
  rememberBlockEnd(begin);
}

// Skips a braced function body and returns the span between its braces.
inline Parser::Span Parser::skipBody() {
  const uint32_t begin = token_.start;
  advance(); // {
  Span body{begin + 1U, 0};
  skipStatements(begin);
  body.end = token_.start;
  expect(detail::TokenType::RightBrace, ErrorCode{49});
  return body;
}

// Tells whether a name already appears in the text before its declaration.
// Repeated `var` declarations outside of any braces do not count.
inline bool Parser::usedBefore(uint32_t begin, Span name, bool variable) const {
  detail::NameScanner scan(source_, begin, name.begin, true);
  const uint32_t length = name.end - name.begin;
  bool declaredBefore = false;
  bool afterVar = false;
  while (scan.nextVariable()) {
    if (scan.length() == length &&
        std::memcmp(source_ + scan.start, source_ + name.begin, length) == 0) {
      if (variable && afterVar && scan.braces == 0)
        declaredBefore = true;
      else if (!declaredBefore)
        return true;
    }
    afterVar = scan.is("var");
  }
  return false;
}

// Tells whether a function in the value of `name = ...` refers to the name,
// as in `const timer = setTimeout(() => stop(timer))`.
inline bool Parser::usedInside(Span name, uint32_t end) const {
  detail::NameScanner scan(source_, name.end, end, true);
  const uint32_t length = name.end - name.begin;
  bool function = false;
  if (scan.next() != '=')
    return false;
  for (int32_t depth = 0; depth >= 0;) {
    const uint32_t before = scan.position;
    const char kind = scan.next();
    if (kind == detail::NameScanner::kEnd ||
        (depth == 0 && (kind == ';' || kind == ',')))
      return false;
    if (kind == detail::NameScanner::kName) {
      if (depth == 0 && std::memchr(source_ + before, '\n', scan.start - before))
        return false; // The next statement
      if (function && scan.length() == length &&
          std::memcmp(source_ + scan.start, source_ + name.begin, length) == 0)
        return true;
    }
    function |= kind == detail::NameScanner::kArrow || scan.is("function") ||
                kind == '{'; // Methods
    depth += (kind == '(' || kind == '[' || kind == '{') -
             (kind == ')' || kind == ']' || kind == '}');
  }
  return false;
}

inline bool Parser::declarationFound(Span text, Span name, PatternMode mode,
                                     bool analyze) {
  if (analyze)
    return usedBefore(text.begin, name, mode == PatternMode::HoistVariable) ||
           usedInside(name, text.end);
  hoistName(name, mode, detail::boxed(detail::Tag::Uninitialized));
  return false;
}

// Visits the names that the text declares for its own scope, without parsing
// it: functions and, at function level, `var` in nested statements as well.
// With analyze set it only reports whether hoisting makes any difference;
// otherwise it announces every name to the runtime.
inline bool Parser::findDeclarations(Span text, bool functionLevel,
                                     bool analyze) {
  using Scan = detail::NameScanner;
  // Global let, const and class need no announcement: functions find globals
  // by name when they run.
  const bool lexical = runtime_.callDepth_ != 0 || runtime_.scopeDepth_ != 0;
  Scan scan(source_, text.begin, text.end, false);
  char previous = ';';
  bool operatorWord = false; // `typeof x` and the like go on after the word.
  bool control = false;      // The parentheses belong to `if` or similar.
  bool loop = false;
  uint32_t depth = 0;
  uint32_t parentheses = 0; // Only those of `for` are entered.
  bool listing = false;     // Inside `let a = 1, b`.
  bool nameNext = false;
  uint32_t listDepth = 0;
  uint32_t listParentheses = 0;
  bool bodyNext = false; // The next statement is the body of `if` or similar.
  bool loopIsBody = false;
  bool mayNotRun = false; // As in `if (a) var b`.
  PatternMode mode = PatternMode::HoistVariable;
  while (runtime_.error_.message[0] == '\0') {
    const char kind = scan.next();
    if (kind == Scan::kEnd)
      return false;
    const bool nested = depth > 0 || parentheses > 0;
    if (nameNext) {
      nameNext = false;
      if (kind == Scan::kName) {
        if ((analyze && (depth > 0 || mayNotRun)) ||
            declarationFound(text, {scan.start, scan.position}, mode, analyze))
          return true;
        previous = kind;
        operatorWord = control = loop = false;
        continue;
      }
      if (kind == '{' || kind == '[') {
        const Span group{scan.start, 0};
        scan.skipGroup();
        if (analyze) {
          if (nested || mayNotRun)
            return true;
          Scan names(source_, group.begin, scan.position, true);
          while (names.nextVariable()) {
            if (usedBefore(text.begin, {names.start, names.position}, false))
              return true;
          }
        } else {
          Parser parser(runtime_, sourceOffset_, group.begin, scan.position,
                        functionBody_, false, asyncBody_);
          parser.pattern(runtime_.undefined(), mode, false);
        }
        previous = '}';
        operatorWord = control = loop = false;
        continue;
      }
      listing = false;
    }
    const bool sameList =
        listing && depth == listDepth && parentheses == listParentheses;
    const bool operandBefore =
        previous == Scan::kLiteral || previous == ')' || previous == ']' ||
        previous == '}' || (previous == Scan::kName && !operatorWord);
    const char before = previous;
    const bool isBody = bodyNext;
    bodyNext = false;
    previous = kind;
    switch (kind) {
    case '{':
      depth++;
      break;
    case '}':
      if (depth == 0)
        return false; // The end of the block.
      depth--;
      listing = listing && depth >= listDepth;
      break;
    case '(': {
      if (loop) {
        parentheses++;
        break;
      }
      const bool method = operandBefore && before != ')' && !control;
      scan.skipGroup();
      previous = ')';
      bodyNext = control;
      Scan ahead = scan;
      if (method && ahead.next() == '{') {
        scan = ahead;
        scan.skipGroup();
        previous = '}';
      }
      break;
    }
    case ')':
      if (parentheses > 0)
        bodyNext = --parentheses == 0;
      listing = listing && parentheses >= listParentheses;
      break;
    case '[':
      scan.skipGroup();
      previous = ']';
      break;
    case Scan::kArrow: {
      Scan ahead = scan;
      if (ahead.next() == '{') {
        scan = ahead;
        scan.skipGroup();
        previous = '}';
      }
      break;
    }
    case ';':
      listing = listing && !sameList;
      break;
    case ',':
      nameNext = sameList;
      break;
    case Scan::kName: {
      operatorWord = control = loop = false;
      if (before == '.')
        break;
      if (sameList && operandBefore && !scan.is("in") && !scan.is("of") &&
          !scan.is("instanceof"))
        listing = false; // The statement ended without a semicolon.
      if (sameList && parentheses > 0 && (scan.is("in") || scan.is("of")))
        listing = false; // for (var key in a, b) declares only `key`.
      const bool starts = !nested && (operandBefore || before == ';');
      const uint32_t begin = scan.start;
      if (scan.is("async")) {
        Scan ahead = scan;
        if (ahead.next() == Scan::kName && ahead.is("function"))
          scan = ahead;
      }
      if (scan.is("function")) {
        char item = scan.next();
        const Span name{scan.start, scan.position};
        const bool declaration = starts && item == Scan::kName;
        if (item == Scan::kName)
          item = scan.next();
        if (item == '(')
          scan.skipGroup();
        if (scan.next() == '{')
          scan.skipGroup();
        previous = '}';
        if (!declaration)
          break;
        if (analyze)
          return true;
        // Until hoist() creates it, the variable tells where the function is.
        hoistName(name, PatternMode::HoistLet,
                  detail::boxed(detail::Tag::Uninitialized,
                                uint64_t(begin) + 1U));
        break;
      }
      if (scan.is("class")) {
        Scan ahead = scan;
        char item = ahead.next();
        if (item != Scan::kName && item != '{')
          break; // A member named `class`.
        const Span name{ahead.start, ahead.position};
        const bool declaration =
            starts && lexical && item == Scan::kName && !ahead.is("extends");
        while (item != '{' && item != Scan::kEnd) {
          item = ahead.next();
          if (item == '(' || item == '[')
            ahead.skipGroup();
        }
        ahead.skipGroup();
        scan = ahead;
        previous = '}';
        if (declaration &&
            declarationFound(text, name, PatternMode::HoistLet, analyze))
          return true;
        break;
      }
      const bool isVar = scan.is("var");
      const bool isConst = scan.is("const");
      if (isVar || isConst || scan.is("let")) {
        operatorWord = true;
        if (isVar ? !functionLevel : nested || !lexical)
          break;
        mode = isVar     ? PatternMode::HoistVariable
               : isConst ? PatternMode::HoistConst
                         : PatternMode::HoistLet;
        listing = nameNext = true;
        mayNotRun = isBody || (parentheses > 0 && loopIsBody);
        listDepth = depth;
        listParentheses = parentheses;
        break;
      }
      loop = scan.is("for");
      if (loop)
        loopIsBody = isBody;
      bodyNext = scan.is("else") || scan.is("do");
      control = scan.is("if") || scan.is("while") || scan.is("switch") ||
                scan.is("catch");
      static const char *const operators[] = {
          "return", "typeof", "void",  "delete",  "new",     "throw", "in",
          "of",     "case",   "await", "default", "extends", "instanceof"};
      for (const char *word : operators)
        operatorWord = operatorWord || scan.is(word);
      break;
    }
    default:
      break;
    }
  }
  return false;
}

inline void Parser::hoistName(Span name, PatternMode mode, Value value) {
  const Runtime::NameRef reference{source_ + name.begin,
                                   static_cast<uint16_t>(name.end - name.begin),
                                   sourceOffset_};
  const bool function = detail::payloadOf(value) != 0;
  const int existing = runtime_.findInScope(reference);
  if (existing < 0) {
    runtime_.pushBinding(reference,
                         mode == PatternMode::HoistVariable
                             ? runtime_.undefined()
                             : value,
                         mode == PatternMode::HoistConst ? 1U : 0U);
    return;
  }
  if (mode == PatternMode::HoistVariable)
    return;
  detail::Binding &binding = runtime_.bindings_[existing];
  if (!function || binding.constant != 0) {
    runtime_.setError(ErrorCode{11}, source_, name.begin);
    return;
  }
  binding.name = reference.data; // The last function of a name wins.
  binding.nameOwner = reference.owner;
  runtime_.storeBinding(static_cast<size_t>(existing), value);
}

// Announces the names declared in the text and creates its functions, so that
// code and closures can refer to declarations further down.
inline void Parser::hoist(Span text, bool functionLevel) {
  const uint16_t marker = runtime_.bindingCount_;
  findDeclarations(text, functionLevel, false);
  for (size_t i = runtime_.frameBase_; i < runtime_.bindingCount_ &&
                                       runtime_.error_.message[0] == '\0';
       i++) {
    const Value pending = runtime_.bindingValue(i);
    if (detail::tagOf(pending) != detail::Tag::Uninitialized ||
        detail::payloadOf(pending) == 0)
      continue;
    Parser parser(runtime_, sourceOffset_,
                  static_cast<uint32_t>(detail::payloadOf(pending) - 1U), end_,
                  true);
    uint16_t flags = detail::kNoSelfName;
    if (parser.accept(detail::TokenType::Async))
      flags |= detail::kAsyncFunction;
    const Value function =
        parser.traditionalFunction(true, flags, nullptr).value;
    if (runtime_.error_.message[0] == '\0')
      runtime_.storeBinding(i, function);
  }
  if (runtime_.error_.message[0] == '\0')
    return;
  // Leave nothing half-announced behind for the next script to find.
  for (size_t i = runtime_.frameBase_; i < marker; i++) {
    const Value pending = runtime_.bindingValue(i);
    if (detail::tagOf(pending) == detail::Tag::Uninitialized &&
        detail::payloadOf(pending) != 0)
      runtime_.storeBinding(i, runtime_.undefined());
  }
  runtime_.bindingCount_ = marker;
  if (runtime_.globalBindingCount_ > marker)
    runtime_.globalBindingCount_ = marker;
}

inline void Parser::hoistFunction(detail::FunctionPayload &function) {
  const Span body{function.bodyStart, function.bodyEnd};
  if ((function.flags & detail::kHoistingKnown) == 0) {
    const bool needed = body.end - body.begin > kMaxHoistingAnalysis ||
                        findDeclarations(body, true, true);
    function.flags |= needed ? detail::kHoistingKnown | detail::kHoistingNeeded
                             : detail::kHoistingKnown;
    if (detail::SkipSpan *known = knownBlock(body.begin - 1U))
      known->source |= needed ? detail::kBlockHoistingKnown |
                                    detail::kBlockHoistingNeeded
                              : detail::kBlockHoistingKnown;
  }
  if ((function.flags & detail::kHoistingNeeded) != 0)
    hoist(body, true);
}

inline void Parser::hoistBlock(uint32_t begin) {
  const Span body{begin + 1U, end_};
  const detail::SkipSpan *known = knownBlock(begin);
  bool needed = false;
  if (known != nullptr && (known->source & detail::kBlockHoistingKnown) != 0) {
    needed = (known->source & detail::kBlockHoistingNeeded) != 0;
  } else {
    needed = findDeclarations(body, false, true);
    if (detail::SkipSpan *span = skipSpan(begin)) {
      if (known == nullptr)
        *span = {sourceOffset_, begin, 0};
      span->source |= needed ? detail::kBlockHoistingKnown |
                                   detail::kBlockHoistingNeeded
                             : detail::kBlockHoistingKnown;
    }
  }
  if (needed)
    hoist(body, false);
}

inline Parser::Flow Parser::block(bool execute, bool createScope) {
  const uint32_t begin = token_.start;
  expect(detail::TokenType::LeftBrace, ErrorCode{72});
  const uint16_t marker =
      execute && createScope ? runtime_.enterScope() : runtime_.bindingCount_;
  if (execute)
    hoistBlock(begin);
  Flow result{FlowKind::Normal, runtime_.undefined()};
  while (token_.type != detail::TokenType::RightBrace &&
         token_.type != detail::TokenType::End &&
         runtime_.error_.message[0] == '\0') {
    if (!execute || result.kind != FlowKind::Normal) {
      skipStatements(begin);
      break;
    }
    result = statement(true);
  }
  expect(detail::TokenType::RightBrace, ErrorCode{49});
  if (execute && createScope) {
    runtime_.leaveScope(marker);
  }
  return result;
}

inline Parser::Flow Parser::declaration(bool execute, bool consumeEnd) {
  const bool constant = token_.type == detail::TokenType::Const;
  const bool variable = token_.type == detail::TokenType::Var;
  const PatternMode mode = constant   ? PatternMode::DeclareConst
                           : variable ? PatternMode::DeclareVariable
                                      : PatternMode::Declare;
  advance(); // let / var / const
  do {
    if (token_.type == detail::TokenType::LeftBracket ||
        token_.type == detail::TokenType::LeftBrace) {
      const uint32_t begin = token_.start;
      pattern(runtime_.undefined(), mode, false);
      const Span span{begin, token_.start};
      if (!accept(detail::TokenType::Assign)) {
        syntax(ErrorCode{74});
        return {FlowKind::Normal, runtime_.undefined()};
      }
      Value value = assignment(execute).value;
      if (execute && runtime_.error_.message[0] == '\0') {
        applyPatternSpan(span, value, mode);
      }
      continue;
    }
    if (!identifierToken(token_.type)) {
      syntax(ErrorCode{73});
      return {FlowKind::Normal, runtime_.undefined()};
    }
    const detail::Token nameToken = token_;
    advance();
    Value value = runtime_.undefined();
    const bool initialized = accept(detail::TokenType::Assign);
    const Runtime::NameRef name{source_ + nameToken.start,
                                static_cast<uint16_t>(nameToken.length),
                                sourceOffset_};
    if (initialized) {
      // `var a = a === undefined ? 1 : a` reads its own variable.
      if (execute && variable)
        runtime_.defineVariable(name, nullptr);
      value = assignment(execute).value;
    } else if (constant) {
      syntax(ErrorCode{74});
      return {FlowKind::Normal, runtime_.undefined()};
    }
    if (execute && runtime_.error_.message[0] == '\0') {
      if (variable)
        runtime_.defineVariable(name, initialized ? &value : nullptr);
      else
        runtime_.defineBinding(name, value, constant);
    }
  } while (accept(detail::TokenType::Comma));
  if (consumeEnd) {
    terminator();
  }
  return {FlowKind::Normal, runtime_.undefined()};
}

inline Parser::Flow Parser::functionDeclaration(bool execute,
                                                 bool asyncBody) {
  if (asyncBody) {
    advance(); // async
  }
  if (token_.type != detail::TokenType::Function) {
    syntax(ErrorCode{75});
    return {FlowKind::Normal, runtime_.undefined()};
  }
  const detail::Token nameToken = detail::Lexer(lexer_).next();
  if (!identifierToken(nameToken.type)) {
    syntax(ErrorCode{76});
    return {FlowKind::Normal, runtime_.undefined()};
  }
  const Runtime::NameRef name{source_ + nameToken.start,
                              static_cast<uint16_t>(nameToken.length),
                              sourceOffset_};
  const int hoisted = execute ? runtime_.findInScope(name) : -1;
  Value function = runtime_.undefined();
  if (hoisted >= 0)
    function = runtime_.bindingValue(static_cast<size_t>(hoisted));
  const detail::FunctionPayload *known = runtime_.functionPayload(function);
  if (known != nullptr && known->source == sourceOffset_ &&
      known->name.start == nameToken.start) {
    lexer_.seek(known->bodyEnd); // Created by hoist(), so step over it.
    advance();
    expect(detail::TokenType::RightBrace, ErrorCode{49});
  } else {
    // An existing variable means that hoisting replaced this function by a
    // later one of the same name, or that the script has assigned to it.
    const bool create = execute && hoisted < 0;
    if (create) // First, because the function may refer to itself.
      runtime_.pushBinding(name, detail::boxed(detail::Tag::Uninitialized), 0);
    const Value created =
        traditionalFunction(create,
                            static_cast<uint16_t>(
                                detail::kNoSelfName |
                                (asyncBody ? detail::kAsyncFunction : 0)),
                            nullptr)
            .value;
    if (create && runtime_.error_.message[0] == '\0') {
      function = created;
      runtime_.defineBinding(name, function, false);
    }
  }
  accept(detail::TokenType::Semicolon);
  return {FlowKind::Normal, function};
}

inline Parser::Flow Parser::classDeclaration(bool execute) {
  const detail::Token nameToken = detail::Lexer(lexer_).next();
  if (!identifierToken(nameToken.type)) {
    syntax(ErrorCode{254});
    return {FlowKind::Normal, runtime_.undefined()};
  }
  const bool global = runtime_.callDepth_ == 0 && runtime_.scopeDepth_ == 0;
  const Value value = classDefinition(execute, global);
  if (execute && !global && runtime_.error_.message[0] == '\0')
    runtime_.defineBinding({source_ + nameToken.start,
                            static_cast<uint16_t>(nameToken.length),
                            sourceOffset_},
                           value, false);
  accept(detail::TokenType::Semicolon);
  return {FlowKind::Normal, value};
}

inline uint32_t Parser::classStatics(ClassParts &parts) {
  if (parts.statics == 0) {
    const Value created = runtime_.makeObject();
    if (runtime_.isUndefined(created))
      return 0;
    parts.statics = Runtime::offsetOf(created);
    runtime_.header(parts.statics)->reserved |=
        runtime_.header(parts.prototype)->reserved & detail::kLevelMask;
  }
  return parts.statics;
}

// A global class is defined here, because its static fields may refer to it.
[[gnu::noinline]] inline Value Parser::classDefinition(bool execute,
                                                       bool global) {
  using T = detail::TokenType;
  NestingGuard nesting(*this);
  if (!nesting)
    return runtime_.undefined();
  advance(); // class
  ClassParts parts;
  parts.constructor = runtime_.undefined();
  if (identifierToken(token_.type)) {
    parts.name = {token_.start, static_cast<uint16_t>(token_.length), 0};
    advance();
  }
  Value parent = runtime_.undefined();
  const bool derived = accept(T::Extends);
  if (derived)
    parent = postfix(execute, false).value;
  const uint32_t begin = token_.start;
  if (token_.type != T::LeftBrace)
    syntax(ErrorCode{254});
  if (runtime_.error_.message[0] != '\0')
    return runtime_.undefined();
  if (!execute) {
    detail::NameScanner scan(source_, begin + 1U, end_, false);
    scan.skipGroup();
    lexer_.seek(scan.start); // The closing brace, or the end if it is missing.
    advance();
    expect(T::RightBrace, ErrorCode{49});
    return runtime_.undefined();
  }

  const Value prototype = runtime_.makeObject();
  if (runtime_.isUndefined(prototype) ||
      !runtime_.linkClass(Runtime::offsetOf(prototype), parent, derived)) {
    runtime_.setErrorLocation(source_, begin);
    return runtime_.undefined();
  }
  parts.prototype = Runtime::offsetOf(prototype);
  parts.flags = static_cast<uint16_t>(detail::kClass | detail::kNoSelfName |
                                      (derived ? detail::kDerived : 0));
  const Runtime::NameRef name{source_ + parts.name.start, parts.name.length,
                              sourceOffset_};
  const bool inner = !global && name.length > 0;
  const uint16_t marker = runtime_.enterScope();
  if (inner) // Methods share this variable, which gets its value below.
    runtime_.pushBinding(name, detail::boxed(detail::Tag::Uninitialized), 1U);
  advance(); // {
  classMembers(ClassPass::Methods, parts);
  const Span body{begin + 1U, token_.start};
  expect(T::RightBrace, ErrorCode{49});
  if (parts.staticFields)
    classStatics(parts);

  Value function = parts.constructor;
  if (runtime_.error_.message[0] == '\0' && runtime_.isUndefined(function))
    function = runtime_.makeFunction(
        sourceOffset_, body.begin, body.begin, nullptr, 0,
        parts.flags | detail::kImplicitConstructor, parts.name, 0,
        parts.prototype);
  if (runtime_.error_.message[0] == '\0')
    runtime_.finishClass(function, parts.prototype, parts.statics, parent,
                         derived);
  constexpr uint16_t fieldFlags =
      detail::kMethod | detail::kFields | detail::kNoSelfName;
  if (parts.instanceFields && runtime_.error_.message[0] == '\0') {
    const Value fields =
        closure(body, nullptr, 0, fieldFlags, {}, parts.prototype);
    if (runtime_.error_.message[0] == '\0' &&
        runtime_.defineHidden(parts.prototype, " fields", 7, fields))
      runtime_.functionPayload(function)->flags |= detail::kHasFields;
  }
  if (inner && runtime_.error_.message[0] == '\0')
    runtime_.storeBinding(marker, function);
  Value fields = runtime_.undefined();
  if (parts.staticFields && runtime_.error_.message[0] == '\0')
    fields = closure(body, nullptr, 0, fieldFlags | detail::kStaticFields, {},
                     parts.statics);
  runtime_.leaveScope(marker);
  if (global && runtime_.error_.message[0] == '\0')
    runtime_.defineBinding(name, function, false);
  if (parts.staticFields && runtime_.error_.message[0] == '\0') {
    runtime_.callValue(fields, function, nullptr, 0);
    if (runtime_.error_.message[0] == '\0')
      runtime_.releaseCallback(fields);
  }
  return runtime_.error_.message[0] == '\0' ? function : runtime_.undefined();
}

inline void Parser::classMembers(ClassPass pass, ClassParts &parts) {
  using T = detail::TokenType;
  const bool define = pass == ClassPass::Methods;
  while (token_.type != T::RightBrace && token_.type != T::End &&
         runtime_.error_.message[0] == '\0') {
    if (accept(T::Semicolon))
      continue;
    const bool isStatic =
        modifier("static") ||
        (token_.length == 6 && peekType() == T::LeftBrace &&
         std::memcmp(source_ + token_.start, "static", 6) == 0);
    if (isStatic)
      advance();
    const bool initialise = pass == (isStatic ? ClassPass::StaticFields
                                              : ClassPass::InstanceFields);
    if (isStatic && token_.type == T::LeftBrace) {
      parts.staticFields = true;
      block(initialise);
      continue;
    }
    const bool getter = modifier("get");
    const bool setter = !getter && modifier("set");
    const bool asyncMethod = modifier("async");
    const bool modified = getter || setter || asyncMethod;
    if (modified)
      advance();
    PropertyKey key;
    bool execute = define || initialise;
    if (token_.type == T::LeftBracket) {
      // What the member is shows only behind the name. Computing it may run
      // code, so that must happen in one pass.
      const detail::Lexer lexer = lexer_;
      const detail::Token token = token_;
      propertyKey(false, key);
      execute = execute && (token_.type == T::LeftParen) == define;
      if (execute) {
        lexer_ = lexer;
        token_ = token;
      }
    }
    if ((execute || key.token.type != T::LeftBracket) &&
        !propertyKey(execute, key))
      return;
    const bool hidden = key.named && key.data[0] == '#';

    if (token_.type == T::LeftParen) {
      if (!isStatic && !modified && key.named && key.length == 11 &&
          std::memcmp(key.data, "constructor", 11) == 0) {
        const Value function =
            functionTail(define, parts.flags, parts.name, parts.prototype)
                .value;
        if (define)
          parts.constructor = function;
        continue;
      }
      const uint32_t home = !define    ? 0
                            : isStatic ? classStatics(parts)
                                       : parts.prototype;
      const detail::ParameterSpan name =
          key.named ? detail::ParameterSpan{key.token.start,
                                            static_cast<uint16_t>(key.length),
                                            0}
                    : detail::ParameterSpan{};
      const Value method =
          functionTail(define,
                       static_cast<uint16_t>(
                           detail::kMethod | detail::kNoSelfName |
                           (asyncMethod ? detail::kAsyncFunction : 0)),
                       name, home)
              .value;
      if (!define || runtime_.error_.message[0] != '\0')
        continue;
      const uint16_t mark = hidden ? runtime_.privateMark(home) : 1U;
      if (getter || setter)
        runtime_.defineAccessor(home, key.data, key.length,
                                getter ? method : runtime_.undefined(),
                                setter ? method : runtime_.undefined(), mark);
      else
        runtime_.defineHidden(home, key.data, key.length, method, mark);
      continue;
    }

    (isStatic ? parts.staticFields : parts.instanceFields) = true;
    Value value = runtime_.undefined();
    if (accept(T::Assign))
      value = assignment(initialise).value;
    if (modified || (!accept(T::Semicolon) && token_.type != T::RightBrace &&
                     token_.type != T::End && !token_.newlineBefore))
      syntax(ErrorCode{254});
    if (!initialise || runtime_.error_.message[0] != '\0')
      continue;
    const uint32_t fields = runtime_.requireFields(runtime_.thisValue_);
    if (fields == 0)
      return;
    if (hidden)
      runtime_.defineHidden(
          fields, key.data, key.length, value,
          runtime_.privateMark(
              runtime_
                  .functionPayload(detail::boxed(detail::Tag::Function,
                                                 runtime_.activeFunction_))
                  ->home));
    else
      runtime_.objectSet(detail::boxed(detail::Tag::Object, fields), key.data,
                         key.length, value);
  }
}

inline Parser::Flow Parser::importStatement(bool execute) {
  using T = detail::TokenType;
  if (!moduleTopLevel()) {
    syntax(ErrorCode{242});
    return {FlowKind::Normal, runtime_.undefined()};
  }
  advance(); // import

  enum class Kind : uint8_t { SideEffect, Default, Named, Namespace };
  Kind kind = Kind::SideEffect;
  detail::Token local;
  Span named;

  if (token_.type != T::String) {
    if (token_.type == T::LeftBrace) {
      kind = Kind::Named;
      advance();
      named.begin = token_.start;
      while (token_.type != T::RightBrace && token_.type != T::End &&
             runtime_.error_.message[0] == '\0') {
        if (!identifierToken(token_.type)) {
          syntax(ErrorCode{243});
          break;
        }
        advance();
        if (accept(T::As)) {
          if (!identifierToken(token_.type)) {
            syntax(ErrorCode{243});
            break;
          }
          advance();
        }
        if (!accept(T::Comma))
          break;
      }
      named.end = token_.start;
      expect(T::RightBrace, ErrorCode{243});
    } else if (accept(T::Star)) {
      kind = Kind::Namespace;
      expect(T::As, ErrorCode{243});
      if (!identifierToken(token_.type)) {
        syntax(ErrorCode{243});
        return {FlowKind::Normal, runtime_.undefined()};
      }
      local = token_;
      advance();
    } else if (identifierToken(token_.type)) {
      kind = Kind::Default;
      local = token_;
      advance();
    } else {
      syntax(ErrorCode{243});
      return {FlowKind::Normal, runtime_.undefined()};
    }
    expect(T::From, ErrorCode{243});
  }

  if (token_.type != T::String) {
    syntax(ErrorCode{243});
    return {FlowKind::Normal, runtime_.undefined()};
  }
  const detail::Token pathToken = token_;
  Value path = execute ? stringLiteral(pathToken) : runtime_.undefined();
  advance();
  terminator();
  if (!execute || runtime_.error_.message[0] != '\0')
    return {FlowKind::Normal, runtime_.undefined()};

  Value imported = runtime_.requireModule(path, sourceOffset_);
  if (runtime_.error_.message[0] != '\0')
    return {FlowKind::Normal, runtime_.undefined()};
  if (kind == Kind::SideEffect)
    return {FlowKind::Normal, imported};

  if (kind == Kind::Default) {
    Value value = imported;
    if (detail::tagOf(imported) == detail::Tag::Object &&
        runtime_.findProperty(imported, "default", 7) != 0) {
      value = runtime_.objectGet(imported, "default", 7);
    }
    runtime_.defineBinding(
        Runtime::NameRef{source_ + local.start,
                         static_cast<uint16_t>(local.length), sourceOffset_},
        value, true);
  } else if (kind == Kind::Namespace) {
    runtime_.defineBinding(
        Runtime::NameRef{source_ + local.start,
                         static_cast<uint16_t>(local.length), sourceOffset_},
        imported, true);
  } else {
    detail::Lexer scan(source_, named.begin, named.end, runtime_.lexerCache_,
                       runtime_.lexerCacheMask_, sourceOffset_);
    detail::Token importedName = scan.next();
    while (importedName.type != T::End &&
           runtime_.error_.message[0] == '\0') {
      detail::Token localName = importedName;
      detail::Token next = scan.next();
      if (next.type == T::As) {
        localName = scan.next();
        next = scan.next();
      }
      const Value value = runtime_.getProperty(
          imported, source_ + importedName.start, importedName.length);
      if (runtime_.error_.message[0] == '\0') {
        runtime_.defineBinding(
            Runtime::NameRef{source_ + localName.start,
                             static_cast<uint16_t>(localName.length),
                             sourceOffset_},
            value, true);
      }
      if (next.type != T::Comma)
        break;
      importedName = scan.next();
    }
  }
  return {FlowKind::Normal, imported};
}

inline Parser::Flow Parser::exportStatement(bool execute) {
  using T = detail::TokenType;
  if (!moduleTopLevel()) {
    syntax(ErrorCode{242});
    return {FlowKind::Normal, runtime_.undefined()};
  }
  advance(); // export

  if (accept(T::Default)) {
    const bool named = (token_.type == T::Function || token_.type == T::Class) &&
                       identifierToken(peekType());
    if (named) {
      const Flow result = token_.type == T::Class
                              ? classDeclaration(execute)
                              : functionDeclaration(execute, false);
      if (execute && runtime_.error_.message[0] == '\0')
        runtime_.setModuleExport(sourceOffset_, "default", 7, result.value);
      return result;
    }
    Value value = assignment(execute).value;
    terminator();
    if (execute && runtime_.error_.message[0] == '\0')
      runtime_.setModuleExport(sourceOffset_, "default", 7, value);
    return {FlowKind::Normal, value};
  }

  if (token_.type == T::Const || token_.type == T::Let ||
      token_.type == T::Var) {
    const bool constant = token_.type == T::Const;
    const bool variable = token_.type == T::Var;
    advance();
    if (!identifierToken(token_.type)) {
      syntax(ErrorCode{244});
      return {FlowKind::Normal, runtime_.undefined()};
    }
    const detail::Token name = token_;
    advance();
    Value value = runtime_.undefined();
    const bool initialized = accept(T::Assign);
    if (initialized)
      value = assignment(execute).value;
    else if (constant)
      syntax(ErrorCode{74});
    if (token_.type == T::Comma)
      syntax(ErrorCode{244});
    terminator();
    if (execute && runtime_.error_.message[0] == '\0' &&
        declareName(name, value,
                    constant   ? PatternMode::DeclareConst
                    : variable ? PatternMode::DeclareVariable
                               : PatternMode::Declare)) {
      runtime_.setModuleExport(sourceOffset_, source_ + name.start,
                               name.length, value);
    }
    return {FlowKind::Normal, value};
  }

  if (token_.type == T::Function || token_.type == T::Async ||
      token_.type == T::Class) {
    detail::Lexer ahead = lexer_;
    if (token_.type == T::Async)
      ahead.next();
    const detail::Token name = ahead.next();
    const Flow result =
        token_.type == T::Class
            ? classDeclaration(execute)
            : functionDeclaration(execute, token_.type == T::Async);
    if (execute && runtime_.error_.message[0] == '\0')
      runtime_.setModuleExport(sourceOffset_, source_ + name.start,
                               name.length, result.value);
    return result;
  }

  if (accept(T::LeftBrace)) {
    while (token_.type != T::RightBrace && token_.type != T::End &&
           runtime_.error_.message[0] == '\0') {
      if (!identifierToken(token_.type)) {
        syntax(ErrorCode{244});
        break;
      }
      const detail::Token local = token_;
      detail::Token exported = local;
      advance();
      if (accept(T::As)) {
        if (!identifierToken(token_.type)) {
          syntax(ErrorCode{244});
          break;
        }
        exported = token_;
        advance();
      }
      if (execute) {
        const Runtime::NameRef reference{
            source_ + local.start, static_cast<uint16_t>(local.length),
            sourceOffset_};
        const int binding = runtime_.findBinding(reference);
        if (binding < 0) {
          runtime_.setError(detail::ErrorKind::ReferenceError, ErrorCode{61},
                            source_, local.start);
        } else {
          runtime_.setModuleExport(sourceOffset_, source_ + exported.start,
                                   exported.length,
                                   readVariable(binding, local.start));
        }
      }
      if (!accept(T::Comma))
        break;
    }
    expect(T::RightBrace, ErrorCode{244});
    terminator();
    return {FlowKind::Normal, runtime_.undefined()};
  }

  syntax(ErrorCode{244});
  return {FlowKind::Normal, runtime_.undefined()};
}

inline Parser::Flow Parser::ifStatement(bool execute) {
  advance();
  expect(detail::TokenType::LeftParen, ErrorCode{50});
  Expression condition = sequence(execute);
  expect(detail::TokenType::RightParen, ErrorCode{53});
  const bool truth = execute && runtime_.isTruthy(condition.value);
  Flow chosen = statement(truth);
  if (accept(detail::TokenType::Else)) {
    Flow other = statement(execute && !truth);
    if (execute && !truth) {
      chosen = other;
    }
  }
  return execute ? chosen
                 : Flow{FlowKind::Normal, runtime_.undefined()};
}

inline Parser::Flow Parser::switchStatement(bool execute) {
  using T = detail::TokenType;
  advance();
  expect(T::LeftParen, ErrorCode{50});
  const Value discriminant = sequence(execute).value;
  Runtime::PinScope pins(runtime_);
  pins.add(discriminant);
  expect(T::RightParen, ErrorCode{53});
  const uint32_t open = token_.start;
  expect(T::LeftBrace, ErrorCode{72});
  const uint32_t bodyBegin = token_.start;
  uint32_t selected = UINT32_MAX;
  uint32_t fallback = UINT32_MAX;
  bool matched = false;
  bool hasDefault = false;

  const bool skipped = !execute && jumpToBlockEnd(open);
  while (!skipped && token_.type != T::RightBrace && token_.type != T::End &&
         runtime_.error_.message[0] == '\0') {
    if (accept(T::Case)) {
      Value candidate = sequence(execute && !matched).value;
      expect(T::Colon, ErrorCode{58});
      if (execute && !matched && runtime_.strictEqual(discriminant, candidate)) {
        matched = true;
        selected = token_.start;
      }
      continue;
    }
    if (accept(T::Default)) {
      if (hasDefault) {
        syntax(ErrorCode{228});
        break;
      }
      hasDefault = true;
      expect(T::Colon, ErrorCode{58});
      fallback = token_.start;
      continue;
    }
    statement(false);
  }
  rememberBlockEnd(open);
  const uint32_t bodyEnd = token_.start;
  expect(T::RightBrace, ErrorCode{49});
  if (!execute || runtime_.error_.message[0] != '\0')
    return {FlowKind::Normal, runtime_.undefined()};
  if (!matched)
    selected = fallback;
  if (selected == UINT32_MAX)
    return {FlowKind::Normal, runtime_.undefined()};

  const uint16_t marker = runtime_.enterScope();
  Parser runner(runtime_, sourceOffset_, bodyBegin, bodyEnd, functionBody_,
                loopBody_, asyncBody_, true);
  runner.hoistBlock(open);
  Flow result{FlowKind::Normal, runtime_.undefined()};
  bool active = false;
  while (runner.token_.type != T::End &&
         runtime_.error_.message[0] == '\0') {
    if (!active && runner.token_.start >= selected)
      active = true;
    if (runner.accept(T::Case)) {
      runner.sequence(false);
      runner.expect(T::Colon, ErrorCode{58});
      continue;
    }
    if (runner.accept(T::Default)) {
      runner.expect(T::Colon, ErrorCode{58});
      continue;
    }
    Flow flow = runner.statement(active);
    if (!active || flow.kind == FlowKind::Normal)
      continue;
    if (flow.kind != FlowKind::Break || flow.label != 0)
      result = flow;
    break;
  }
  runtime_.leaveScope(marker);
  return result;
}

inline Parser::Span Parser::captureStatement() {
  const uint32_t begin = token_.start;
  statement(false);
  return {begin, token_.start};
}

inline Parser::Flow Parser::executeStatementSpan(Span span, bool loopBody,
                                                 bool switchBody) {
  Parser nested(runtime_, sourceOffset_, span.begin, span.end, functionBody_,
                loopBody, asyncBody_, switchBody);
  return nested.statement(true);
}

inline Value Parser::executeExpressionSpan(Span span) {
  if (span.begin >= span.end) {
    return runtime_.boolean(true);
  }
  Parser nested(runtime_, sourceOffset_, span.begin, span.end, functionBody_,
                loopBody_, asyncBody_);
  Value value = nested.expression(true);
  if (nested.token_.type != detail::TokenType::End &&
      runtime_.error_.message[0] == '\0') {
    nested.syntax(ErrorCode{77});
  }
  return value;
}

inline Parser::Flow Parser::whileStatement(bool execute) {
  const uint32_t label = takeLabel();
  Flow result{FlowKind::Normal, runtime_.undefined()};
  advance();
  expect(detail::TokenType::LeftParen, ErrorCode{50});
  const uint32_t conditionBegin = token_.start;
  sequence(false);
  const Span condition{conditionBegin, token_.start};
  expect(detail::TokenType::RightParen, ErrorCode{53});
  const Span body = captureStatement();
  if (!execute || runtime_.error_.message[0] != '\0') {
    return {FlowKind::Normal, runtime_.undefined()};
  }
  while (runtime_.isTruthy(executeExpressionSpan(condition)) &&
         runtime_.error_.message[0] == '\0') {
    if (!runtime_.step(source_, body.begin)) {
      break;
    }
    runtime_.collectInLoop();
    if (endsLoop(executeStatementSpan(body, true), label, result))
      break;
  }
  return result;
}

inline Parser::Flow Parser::doWhileStatement(bool execute) {
  const uint32_t label = takeLabel();
  Flow result{FlowKind::Normal, runtime_.undefined()};
  advance();
  const Span body = captureStatement();
  if (!expect(detail::TokenType::While, ErrorCode{78}) ||
      !expect(detail::TokenType::LeftParen, ErrorCode{50})) {
    return {FlowKind::Normal, runtime_.undefined()};
  }
  const uint32_t conditionBegin = token_.start;
  sequence(false);
  const Span condition{conditionBegin, token_.start};
  expect(detail::TokenType::RightParen, ErrorCode{53});
  if (token_.type == detail::TokenType::Semicolon) {
    advance();
  }
  if (!execute || runtime_.error_.message[0] != '\0') {
    return {FlowKind::Normal, runtime_.undefined()};
  }
  do {
    if (!runtime_.step(source_, body.begin)) {
      break;
    }
    runtime_.collectInLoop();
    if (endsLoop(executeStatementSpan(body, true), label, result))
      break;
  } while (runtime_.isTruthy(executeExpressionSpan(condition)) &&
           runtime_.error_.message[0] == '\0');
  return result;
}

// A loop reads one item at a time, so that it may leave early.
inline bool Parser::requireIterable(Value &value) {
  if (runtime_.openIterable(value))
    return true;
  if (runtime_.error_.line == 0)
    runtime_.setErrorLocation(source_, token_.start);
  return false;
}

inline Value Parser::iterableItems(Value value) {
  const Value items = runtime_.listOf(value);
  if (runtime_.error_.message[0] != '\0' && runtime_.error_.line == 0)
    runtime_.setErrorLocation(source_, token_.start);
  return items;
}

inline size_t Parser::iterableLength(Value iterable) const {
  size_t length = 0;
  return runtime_.isSequence(iterable, &length) ? length
         : detail::tagOf(iterable) == detail::Tag::Map
             ? runtime_.objectPropertyCount(iterable)
             : SIZE_MAX; // An iterator says itself when it is done.
}

inline bool Parser::appendSpread(Value iterable, Value *values, size_t &count,
                                 size_t capacity) {
  const Value items = iterableItems(iterable);
  size_t length = 0;
  if (!runtime_.sequenceLength(items, &length))
    return false;
  if (length > capacity - (count < capacity ? count : capacity) ||
      length > runtime_.options_.maxCallArguments -
                   (count < runtime_.options_.maxCallArguments
                        ? count
                        : runtime_.options_.maxCallArguments)) {
    syntax(ErrorCode{64});
    return false;
  }
  for (size_t i = 0; i < length; i++)
    values[count++] = runtime_.sequenceAt(items, i);
  return true;
}

// for...in keys: object properties in insertion order, or decimal indexes.
inline size_t Parser::keyCount(Value iterable) const {
  size_t length = 0;
  switch (detail::tagOf(iterable)) {
  case detail::Tag::Object:
  case detail::Tag::Function:
    return runtime_.objectPropertyCount(
        detail::boxed(detail::Tag::Object, runtime_.fieldsOf(iterable)));
  case detail::Tag::Set:
    return 0;
  default:
    runtime_.sequenceLength(iterable, &length);
    return length;
  }
}

inline bool Parser::keyAt(Value iterable, size_t index, uint32_t &cursor,
                          Value *key) {
  if (detail::tagOf(iterable) == detail::Tag::Object ||
      detail::tagOf(iterable) == detail::Tag::Function)
    return runtime_.nextKey(runtime_.fieldsOf(iterable), cursor, key);
  *key = runtime_.toStringValue(
      runtime_.number(static_cast<double>(index)));
  return runtime_.error_.message[0] == '\0';
}

inline Parser::Flow Parser::forStatement(bool execute) {
  using T = detail::TokenType;
  const uint32_t label = takeLabel();
  advance();
  expect(T::LeftParen, ErrorCode{50});
  // `var` outlives the loop, which minifiers rely on.
  const bool variable = token_.type == T::Var;
  const bool scoped = execute && !variable;
  const uint16_t scopeMarker =
      scoped ? runtime_.enterScope() : runtime_.bindingCount_;
  const uint32_t initBegin = token_.start;
  bool declarationInit = token_.type == T::Let || token_.type == T::Var ||
                         token_.type == T::Const;
  bool declarationConst = token_.type == T::Const;
  detail::Token firstName;
  bool hasFirstName = false;

  if (declarationInit) {
    advance();
    bool destructuringInit = token_.type == T::LeftBracket ||
                             token_.type == T::LeftBrace;
    Span destructuringPattern;
    const PatternMode mode = declarationConst ? PatternMode::DeclareConst
                             : variable       ? PatternMode::DeclareVariable
                                              : PatternMode::Declare;
    if (destructuringInit) {
      destructuringPattern.begin = token_.start;
      pattern(runtime_.undefined(), mode, false);
      destructuringPattern.end = token_.start;
    } else if (!identifierToken(token_.type)) {
      syntax(ErrorCode{79});
    } else {
      firstName = token_;
      hasFirstName = true;
      advance();
    }
    if (token_.type == T::Of || token_.type == T::In) {
      const bool enumerateKeys = token_.type == T::In;
      advance();
      Value iterable =
          (enumerateKeys ? sequence(execute) : assignment(execute)).value;
      if (execute && enumerateKeys)
        iterable = runtime_.plain(iterable, false);
      else if (execute)
        requireIterable(iterable);
      expect(T::RightParen, ErrorCode{53});
      const Span body = captureStatement();
      int binding = -1;
      if (execute && !destructuringInit && hasFirstName &&
          runtime_.error_.message[0] == '\0') {
        const Runtime::NameRef name{source_ + firstName.start,
                                    static_cast<uint16_t>(firstName.length),
                                    sourceOffset_};
        if (variable)
          runtime_.defineVariable(name, nullptr);
        else
          runtime_.defineBinding(name, runtime_.undefined(), declarationConst);
        binding = runtime_.findBinding(name);
      }
      Flow result{FlowKind::Normal, runtime_.undefined()};
      if (execute && (destructuringInit || binding >= 0)) {
        const size_t length =
            enumerateKeys ? keyCount(iterable) : iterableLength(iterable);
        uint32_t cursor = 0;
        Value item;
        LoopRoots roots(runtime_, iterable);
        for (size_t i = 0; i < length &&
                           runtime_.error_.message[0] == '\0';
             i++) {
          if (!destructuringInit)
            item = Value{}; // The script may keep the previous Map pair.
          if (enumerateKeys ? !keyAt(iterable, i, cursor, &item)
                            : !runtime_.nextItem(iterable, i, cursor, &item)) {
            break;
          }
          uint16_t iterationMarker = runtime_.bindingCount_;
          if (destructuringInit) {
            iterationMarker = runtime_.enterScope();
            applyPatternSpan(destructuringPattern, item, mode);
          } else {
            // A new variable per pass, unless `var` keeps the same one.
            if (variable)
              runtime_.storeBinding(static_cast<size_t>(binding), item);
            else
              runtime_.bindings_[binding].value = runtime_.share(item);
          }
          roots.collect(item, cursor);
          Flow flow = executeStatementSpan(body, true);
          if (destructuringInit)
            runtime_.leaveScope(iterationMarker);
          if (endsLoop(flow, label, result))
            break;
        }
      }
      if (scoped) {
        runtime_.leaveScope(scopeMarker);
      }
      return result;
    }

    // A classic loop: go back and run the whole declaration list.
    lexer_.seek(initBegin);
    advance();
    declaration(execute, false);
  } else if (identifierToken(token_.type) &&
             (peekType() == T::Of || peekType() == T::In)) {
    const detail::Token name = token_;
    advance();
    const bool enumerateKeys = token_.type == T::In;
    advance();
    Value iterable =
        (enumerateKeys ? sequence(execute) : assignment(execute)).value;
    if (execute && enumerateKeys)
      iterable = runtime_.plain(iterable, false);
    else if (execute)
      requireIterable(iterable);
    expect(T::RightParen, ErrorCode{53});
    const Span body = captureStatement();
    Flow result{FlowKind::Normal, runtime_.undefined()};
    const Runtime::NameRef nameRef{source_ + name.start,
                                   static_cast<uint16_t>(name.length),
                                   sourceOffset_};
    const int binding = execute ? runtime_.findBinding(nameRef) : -1;
    if (execute && binding < 0)
      syntax(ErrorCode{80});
    const size_t length =
        enumerateKeys ? keyCount(iterable) : iterableLength(iterable);
    uint32_t cursor = 0;
    LoopRoots roots(runtime_, iterable);
    for (size_t i = 0; execute && binding >= 0 && i < length &&
                       runtime_.error_.message[0] == '\0';
         i++) {
      Value item;
      if (enumerateKeys ? !keyAt(iterable, i, cursor, &item)
                        : !runtime_.nextItem(iterable, i, cursor, &item)) {
        break;
      }
      if (!runtime_.assignBinding(static_cast<size_t>(binding), item))
        break;
      roots.collect(item, cursor);
      if (endsLoop(executeStatementSpan(body, true), label, result))
        break;
    }
    if (execute)
      runtime_.leaveScope(scopeMarker);
    return result;
  } else if (token_.type != T::Semicolon) {
    sequence(execute);
  }
  expect(T::Semicolon, ErrorCode{81});

  const uint32_t conditionBegin = token_.start;
  if (token_.type != T::Semicolon) {
    sequence(false);
  }
  const Span condition{conditionBegin, token_.start};
  expect(T::Semicolon, ErrorCode{81});

  const uint32_t incrementBegin = token_.start;
  if (token_.type != T::RightParen) {
    sequence(false);
  }
  const Span increment{incrementBegin, token_.start};
  expect(T::RightParen, ErrorCode{53});
  const Span body = captureStatement();

  Flow result{FlowKind::Normal, runtime_.undefined()};
  if (execute && runtime_.error_.message[0] == '\0') {
    while ((condition.begin == condition.end ||
            runtime_.isTruthy(executeExpressionSpan(condition))) &&
           runtime_.error_.message[0] == '\0') {
      if (!runtime_.step(source_, body.begin)) {
        break;
      }
      runtime_.collectInLoop();
      if (endsLoop(executeStatementSpan(body, true), label, result))
        break;
      if (scoped)
        runtime_.renewCells(scopeMarker);
      if (increment.begin != increment.end) {
        executeExpressionSpan(increment);
      }
    }
  }
  if (scoped) {
    runtime_.leaveScope(scopeMarker);
  }
  return result;
}

inline Parser::Flow Parser::returnStatement(bool execute) {
  advance();
  if (execute && !functionBody_) {
    syntax(ErrorCode{82});
    return {FlowKind::Normal, runtime_.undefined()};
  }
  Value value = runtime_.undefined();
  if (token_.type != detail::TokenType::Semicolon &&
      token_.type != detail::TokenType::RightBrace &&
      token_.type != detail::TokenType::End && !token_.newlineBefore) {
    value = sequence(execute).value;
  }
  terminator();
  return {execute ? FlowKind::Return : FlowKind::Normal, value};
}

inline Parser::Flow Parser::throwStatement(bool execute) {
  const uint32_t throwOffset = token_.start;
  advance();
  if (token_.newlineBefore || token_.type == detail::TokenType::Semicolon ||
      token_.type == detail::TokenType::RightBrace ||
      token_.type == detail::TokenType::End) {
    syntax(ErrorCode{63});
    return {FlowKind::Normal, runtime_.undefined()};
  }
  Value exception = sequence(execute).value;
  terminator();
  if (execute && runtime_.error_.message[0] == '\0')
    runtime_.raiseException(exception, source_, throwOffset);
  return {FlowKind::Normal, runtime_.undefined()};
}

inline Parser::Flow Parser::tryStatement(bool execute) {
  using T = detail::TokenType;
  advance();
  if (token_.type != T::LeftBrace) {
    syntax(ErrorCode{72});
    return {FlowKind::Normal, runtime_.undefined()};
  }
  const Span tryBody = captureStatement();
  const bool hasCatch = accept(T::Catch);
  Span binding;
  Span catchBody;
  if (hasCatch) {
    if (accept(T::LeftParen)) {
      binding.begin = token_.start;
      if (!pattern(runtime_.undefined(), PatternMode::Declare, false))
        syntax(ErrorCode{73});
      binding.end = token_.start;
      expect(T::RightParen, ErrorCode{53});
    }
    if (token_.type != T::LeftBrace)
      syntax(ErrorCode{72});
    else
      catchBody = captureStatement();
  }
  // Not a token of its own, because Promises have a method of that name.
  Span finallyBody;
  const bool hasFinally =
      token_.type == T::Identifier && token_.length == 7 &&
      std::memcmp(source_ + token_.start, "finally", 7) == 0;
  if (hasFinally) {
    advance();
    if (token_.type != T::LeftBrace)
      syntax(ErrorCode{72});
    else
      finallyBody = captureStatement();
  }
  if (!hasCatch && !hasFinally)
    syntax(ErrorCode{73});
  if (!execute || runtime_.error_.message[0] != '\0')
    return {FlowKind::Normal, runtime_.undefined()};

  Flow result = executeStatementSpan(tryBody, loopBody_, switchBody_);
  if (hasCatch && runtime_.error_.message[0] != '\0') {
    const Value exception = runtime_.takeFailure();
    const uint16_t marker = runtime_.enterScope();
    result = {FlowKind::Normal, runtime_.undefined()};
    if (runtime_.error_.message[0] == '\0' &&
        (binding.end == 0 ||
         applyPatternSpan(binding, exception, PatternMode::Declare)))
      result = executeStatementSpan(catchBody, loopBody_, switchBody_);
    runtime_.leaveScope(marker);
  }
  return hasFinally ? finallyBlock(finallyBody, result) : result;
}

// Runs a `finally` block, which hands on what came before it, a pending error
// included, unless it leaves in a way of its own.
[[gnu::noinline]] inline Parser::Flow Parser::finallyBlock(Span body,
                                                           Flow before) {
  const Error error = runtime_.error_;
  const detail::ErrorKind kind = runtime_.failureKind_;
  const bool thrown = runtime_.exceptionPending_;
  const Value exception =
      thrown ? runtime_.exception_ : runtime_.undefined();
  Runtime::PinScope pins(runtime_);
  if (!pins.keep(before.value) || !pins.keep(exception))
    runtime_.collectDepth_ = Runtime::kNeverCollect;
  runtime_.clearError();
  const Flow after = executeStatementSpan(body, loopBody_, switchBody_);
  if (runtime_.error_.message[0] != '\0' || after.kind != FlowKind::Normal)
    return after;
  runtime_.error_ = error;
  runtime_.failureKind_ = kind;
  runtime_.exceptionPending_ = thrown;
  runtime_.exception_ = exception;
  return before;
}

inline Value Runtime::executeModule(detail::ModulePayload &module) {
  const char *source = sourceData(module.source);
  const size_t length = sourceLength(module.source);
  if (source == nullptr) {
    setError(ErrorCode{239}, nullptr, 0);
    cacheModuleFailure(module);
    return undefined();
  }
  const uint32_t savedSource = activeSource_;
  activeSource_ = module.source;
  Parser parser(*this, module.source, 0, static_cast<uint32_t>(length));
  parser.hoist({0, static_cast<uint32_t>(length)}, true);
  const Parser::Flow flow = parser.program(true);
  activeSource_ = savedSource;
  if (flow.kind != Parser::FlowKind::Normal && error_.message[0] == '\0')
    setError(ErrorCode{84}, source, 0);
  if (error_.message[0] != '\0') {
    cacheModuleFailure(module);
    return undefined();
  }
  module.state = 1;
  return moduleExports(module);
}

inline RunResult Runtime::eval(const char *source, size_t length) {
  clearError();
  if (!ready_ || source == nullptr || length > UINT32_MAX) {
    setError(!ready_ ? ErrorCode{217} : ErrorCode{218}, nullptr, 0);
    return {false, undefined()};
  }
  if (running_) {
    setError(ErrorCode{83}, nullptr, 0);
    return {false, undefined()};
  }
  collectGarbage();
  clearSourceCaches();
  Value sourceValue = makeTextBlock(detail::BlockKind::Source,
                                    detail::Tag::Source, source, length);
  const uint32_t sourceBlock = sourceOffset(sourceValue);
  if (sourceBlock == 0 || !pushRoot(sourceValue)) {
    return {false, undefined()};
  }
  stepsRemaining_ = options_.maxSteps;
  beginExecution(0);
  const uint32_t savedSource = activeSource_;
  activeSource_ = sourceBlock;
  Parser parser(*this, sourceBlock, 0, static_cast<uint32_t>(length));
  parser.hoist({0, static_cast<uint32_t>(length)}, true);
  Parser::Flow flow = parser.program(true);
  activeSource_ = savedSource;
  if (flow.kind != Parser::FlowKind::Normal && error_.message[0] == '\0') {
    setError(ErrorCode{84}, sourceData(sourceBlock), 0);
  }
  lastResult_ = share(flow.value);
  running_ = false;
  popRoots(1);
  collectGarbage();
  return {error_.message[0] == '\0',
          error_.message[0] == '\0' ? lastResult_ : undefined()};
}

inline RunResult Runtime::evalModule(const char *source, size_t length,
                                     const char *path) {
  clearError();
  if (!ready_ || source == nullptr || path == nullptr || path[0] == '\0' ||
      length > UINT32_MAX) {
    setError(ErrorCode{232}, nullptr, 0);
    return {false, undefined()};
  }
  if (running_ || moduleHead_ != 0) {
    setError(ErrorCode{245}, nullptr, 0);
    return {false, undefined()};
  }
  collectGarbage();
  clearSourceCaches();
  Value sourceValue = makeTextBlock(detail::BlockKind::Source,
                                    detail::Tag::Source, source, length);
  Value pathValue = makeString(path);
  const uint32_t sourceBlock = sourceOffset(sourceValue);
  if (sourceBlock == 0 || error_.message[0] != '\0')
    return {false, undefined()};
  detail::ModulePayload *module = createModule(pathValue, sourceBlock);
  if (module == nullptr)
    return {false, undefined()};
  entrySource_ = sourceBlock;
  stepsRemaining_ = options_.maxSteps;
  beginExecution(0);
  Value result = executeModule(*module);
  lastResult_ = share(result);
  running_ = false;
  collectGarbage();
  return {error_.message[0] == '\0',
          error_.message[0] == '\0' ? result : undefined()};
}

inline RunResult Runtime::call(const char *name, const Value *args,
                               size_t argc) {
  bool called = false;
  RunResult result = callIfFunction(name, args, argc, &called);
  if (result.ok && !called) {
    setError(ErrorCode{85}, nullptr, 0);
    result.ok = false;
    result.value = undefined();
  }
  return result;
}

inline RunResult Runtime::call(Value function, const Value *args,
                               size_t argc) {
  clearError();
  if (!ready_ || running_ || !isCallable(function) ||
      (args == nullptr && argc != 0) || argc > options_.maxCallArguments) {
    setError(ErrorCode{86}, nullptr, 0);
    return {false, undefined()};
  }
  const uint16_t rootStart = temporaryRootCount_;
  if (!pushRoot(function)) {
    return {false, undefined()};
  }
  for (size_t i = 0; i < argc; i++) {
    if (!pushRoot(args[i])) {
      popRoots(static_cast<uint16_t>(temporaryRootCount_ - rootStart));
      return {false, undefined()};
    }
  }
  stepsRemaining_ = options_.maxSteps;
  beginExecution(collectDepthFor(function));
  Value result = callValue(function, undefined(), args, argc);
  lastResult_ = share(result);
  running_ = false;
  popRoots(static_cast<uint16_t>(temporaryRootCount_ - rootStart));
  collectGarbageIfNeeded();
  return {error_.message[0] == '\0',
          error_.message[0] == '\0' ? result : undefined()};
}

inline RunResult Runtime::callIfFunction(const char *name, const Value *args,
                                         size_t argc, bool *called) {
  clearError();
  if (called != nullptr) {
    *called = false;
  }
  if (!ready_ || running_ || name == nullptr ||
      (args == nullptr && argc != 0) || argc > options_.maxCallArguments) {
    setError(ErrorCode{86}, nullptr, 0);
    return {false, undefined()};
  }
  const uint16_t rootStart = temporaryRootCount_;
  for (size_t i = 0; i < argc; i++) {
    if (!pushRoot(args[i])) {
      popRoots(static_cast<uint16_t>(temporaryRootCount_ - rootStart));
      return {false, undefined()};
    }
  }
  Value function = get(name);
  if (!isCallable(function)) {
    popRoots(static_cast<uint16_t>(temporaryRootCount_ - rootStart));
    collectGarbageIfNeeded();
    return {true, undefined()};
  }
  if (called != nullptr) {
    *called = true;
  }
  stepsRemaining_ = options_.maxSteps;
  beginExecution(collectDepthFor(function));
  Value result = callValue(function, undefined(), args, argc);
  lastResult_ = share(result);
  running_ = false;
  popRoots(static_cast<uint16_t>(temporaryRootCount_ - rootStart));
  collectGarbageIfNeeded();
  return {error_.message[0] == '\0',
          error_.message[0] == '\0' ? result : undefined()};
}

[[gnu::noinline]] inline Value Runtime::callHost(Value function, Value receiver,
                               const Value *args, size_t argc) {
  const detail::Tag tag = detail::tagOf(function);
  if (hasAccessors_ &&
      (tag == detail::Tag::Native || tag == detail::Tag::NativeMethod)) {
    bool bare = !isProxy(receiver);
    for (size_t i = 0; i < argc; i++)
      bare = bare && !isProxy(args[i]);
    if (!bare)
      return callBare(function, receiver, args, argc);
  }
  if (tag == detail::Tag::Native) {
    const size_t index = static_cast<size_t>(detail::payloadOf(function));
    if (index >= nativeCount_ || natives_[index].callback.function == nullptr) {
      return fail(ErrorCode{87});
    }
    return natives_[index].callback.function(*this, args, argc,
                                             natives_[index].userData);
  }
  if (tag == detail::Tag::NativeMethod) {
    const size_t index = static_cast<size_t>(detail::payloadOf(function));
    if (index >= nativeCount_ || natives_[index].callback.method == nullptr) {
      return fail(ErrorCode{88});
    }
    return natives_[index].callback.method(*this, receiver, args, argc,
                                           natives_[index].userData);
  }
  if (tag == detail::Tag::Resolver) {
    const uint64_t encoded = detail::payloadOf(function);
    const Value promise =
        detail::boxed(detail::Tag::Promise, static_cast<uint32_t>(encoded >> 1U));
    settlePromise(promise, argc > 0 ? args[0] : undefined(),
                  (encoded & 1U) != 0);
    return undefined();
  }
  if (tag == detail::Tag::BuiltinFunction) {
    using B = detail::BuiltinFunction;
    const B method = static_cast<B>(detail::payloadOf(function));
    const Value result = callBuiltin(method, receiver, args, argc);
    // These only call the functions they are given, without keeping them.
    const bool callbacks =
        (method >= B::ArrayForEach && method <= B::ArrayEvery) ||
        method == B::ArraySort || method == B::ArrayFindIndex ||
        method == B::ArrayFlatMap || method == B::SetForEach ||
        method == B::StringReplace || method == B::StringReplaceAll ||
        method == B::MapForEach;
    for (size_t i = 0; callbacks && i < argc && error_.message[0] == '\0';
         i++) {
      if (args[i].bits != result.bits)
        releaseCallback(args[i]);
    }
    return result;
  }
  if (tag == detail::Tag::BuiltinObject) {
    const detail::BuiltinObject constructor =
        static_cast<detail::BuiltinObject>(detail::payloadOf(function));
    switch (constructor) {
    case detail::BuiltinObject::Array: {
      if (argc == 1 && isNumber(args[0])) {
        size_t length = 0;
        if (!lengthArgument(args[0], &length))
          return undefined();
        Value array = makeArray(length);
        if (length > 0)
          arraySet(array, length - 1U, undefined());
        return array;
      }
      Value array = makeArray(argc);
      for (size_t i = 0; i < argc; i++) {
        arrayPush(array, args[i]);
      }
      return array;
    }
    case detail::BuiltinObject::Map: {
      Value map = makeMap();
      const uint64_t weak = detail::payloadOf(function) &
                            (detail::kWeakMapType | detail::kWeakSetType);
      if (weak != 0 && !isUndefined(map))
        header(offsetOf(map))->reserved = detail::kWeakMap;
      if (argc == 0 || isUndefined(args[0]) ||
          detail::tagOf(args[0]) == detail::Tag::Null)
        return map;
      if (detail::tagOf(args[0]) == detail::Tag::Map) {
        copyObjectProperties(map, args[0]);
        return map;
      }
      const Value entries = listOf(args[0]);
      for (size_t i = 0;
           i < arrayLength(entries) && error_.message[0] == '\0'; i++) {
        const Value entry = arrayAt(entries, i);
        if (weak == detail::kWeakSetType) {
          mapSet(map, entry, boolean(true));
          continue;
        }
        if (detail::tagOf(entry) != detail::Tag::Array ||
            arrayLength(entry) < 2)
          return fail(ErrorCode{101});
        mapSet(map, arrayAt(entry, 0), arrayAt(entry, 1));
      }
      return map;
    }
    case detail::BuiltinObject::Set:
      return callBuiltin(detail::BuiltinFunction::SetConstructor, undefined(),
                         args, argc);
    case detail::BuiltinObject::Object:
      return argc > 0 && isObjectLike(args[0]) ? args[0] : makeObject();
    case detail::BuiltinObject::Proxy: {
      if (argc < 2 || !detail::isObjectBlock(detail::tagOf(args[0])) ||
          !detail::isObjectBlock(detail::tagOf(args[1]))) {
        setError(detail::ErrorKind::TypeError, ErrorCode{231}, nullptr, 0);
        return undefined();
      }
      const uint32_t offset = allocateBlock(detail::BlockKind::Object,
                                            sizeof(detail::ProxyPayload));
      if (offset == 0)
        return undefined();
      auto *proxy = static_cast<detail::ProxyPayload *>(payload(offset));
      proxy->target = offsetOf(share(args[0]));
      proxy->handler = offsetOf(share(args[1]));
      header(offset)->reserved = detail::kProxy;
      hasAccessors_ = true;
      return detail::boxed(detail::Tag::Object, offset);
    }
    case detail::BuiltinObject::RegExp: {
      const Value pattern = argc > 0 ? args[0] : makeString("");
      const bool copy = inherits(pattern, detail::BuiltinObject::RegExp);
      const Value flags = argc > 1 && !isUndefined(args[1]) ? args[1]
                          : copy ? objectGet(pattern, "flags")
                                 : makeString("");
      const StringView letters = stringView(toStringValue(flags));
      const Value created = makeRegex(
          copy ? objectGet(pattern, "source") : toStringValue(pattern),
          letters.data, letters.size);
      detail::Regex checked;
      prepareSearch(checked, created, makeString(""));
      return created;
    }
    case detail::BuiltinObject::String:
      return argc > 0 ? toStringValue(args[0]) : makeString("");
    case detail::BuiltinObject::Symbol: {
      char mark[16];
      std::snprintf(mark, sizeof(mark), "\xFF%lu\xFF",
                    static_cast<unsigned long>(++symbolCount_));
      return concatenate(makeString(mark), argc > 0 ? args[0] : makeString(""));
    }
    case detail::BuiltinObject::Number:
      return number(argc > 0 ? toNumber(args[0]) : 0.0);
    case detail::BuiltinObject::Boolean:
      return boolean(argc > 0 && isTruthy(args[0]));
    case detail::BuiltinObject::Error:
    case detail::BuiltinObject::TypeError:
    case detail::BuiltinObject::RangeError:
    case detail::BuiltinObject::ReferenceError:
    case detail::BuiltinObject::SyntaxError:
    case detail::BuiltinObject::EvalError:
    case detail::BuiltinObject::UriError: {
      const uint8_t first = static_cast<uint8_t>(detail::BuiltinObject::Error);
      const uint8_t selected = static_cast<uint8_t>(constructor);
      const detail::ErrorKind kind = static_cast<detail::ErrorKind>(
          selected >= first ? selected - first : 0U);
      return makeError(kind, argc > 0 ? args[0] : undefined());
    }
    case detail::BuiltinObject::Date: {
      double milliseconds = static_cast<double>(nowMilliseconds());
      if (argc == 1) {
        if (isString(args[0])) {
          Value parsed = callBuiltin(detail::BuiltinFunction::DateParse,
                                     undefined(), args, 1);
          milliseconds = toNumber(parsed);
        } else {
          milliseconds = toNumber(args[0]);
        }
      } else if (argc > 1) {
        milliseconds = toNumber(callBuiltin(detail::BuiltinFunction::DateUtc,
                                             undefined(), args, argc));
      }
      return makeDate(milliseconds);
    }
    case detail::BuiltinObject::Promise: {
      if (argc != 1 || !isCallable(args[0])) {
        return fail(ErrorCode{90});
      }
      Value promise = makePromise();
      if (isUndefined(promise)) {
        return promise;
      }
      const uint64_t offset = detail::payloadOf(promise);
      Value resolverArgs[2] = {
          detail::boxed(detail::Tag::Resolver, offset << 1U),
          detail::boxed(detail::Tag::Resolver, (offset << 1U) | 1U)};
      callValue(args[0], undefined(), resolverArgs, 2);
      if (error_.message[0] != '\0') {
        settlePromise(promise, takeFailure(), true);
      }
      return promise;
    }
    default:
      return constructor >= detail::BuiltinObject::Uint8Array
                 ? constructTypedArray(constructor, args, argc)
                 : fail(ErrorCode{91});
    }
  }
  if (isProxy(function)) {
    const Value list[2] = {receiver, makeArray(argc)};
    for (size_t i = 0; i < argc; i++)
      arrayPush(list[1], args[i]);
    Value result;
    return trap(offsetOf(function), "apply", list, 2, &result)
               ? result
               : callValue(blockValue(proxyPayload(offsetOf(function)).target),
                           receiver, args, argc);
  }
  setError(detail::ErrorKind::TypeError, ErrorCode{92}, nullptr, 0);
  return undefined();
}

// `new function(...)`. An object that the function returns replaces the one
// created for it, as in JavaScript.
inline Value Runtime::constructValue(Value function, const Value *args,
                                     size_t argc) {
  const detail::FunctionPayload *data = functionPayload(function);
  if (data == nullptr) {
    if (detail::tagOf(function) == detail::Tag::BuiltinFunction) {
      setError(detail::ErrorKind::TypeError, ErrorCode{250}, nullptr, 0);
      return undefined();
    }
    if (isProxy(function)) {
      const Value list[2] = {makeArray(argc), function};
      for (size_t i = 0; i < argc; i++)
        arrayPush(list[0], args[i]);
      Value result;
      return trap(offsetOf(function), "construct", list, 2, &result)
                 ? result
                 : constructValue(
                       blockValue(proxyPayload(offsetOf(function)).target),
                       args, argc);
    }
    return callValue(function, undefined(), args, argc);
  }
  if ((data->flags & detail::kBoundFunction) != 0)
    return callBound(*data, true, args, argc);
  const uint32_t prototype = functionPrototype(function);
  const Value object = prototype != 0 ? makeObject() : undefined();
  if (isUndefined(object)) {
    if (error_.message[0] == '\0')
      setError(detail::ErrorKind::TypeError, ErrorCode{250}, nullptr, 0);
    return undefined();
  }
  objectPayload(offsetOf(object))->parent = prototype;
  return initialise(function, offsetOf(object), args, argc);
}

// Prepares the prototype of a new class.
inline bool Runtime::linkClass(uint32_t prototype, Value parent,
                               bool derived) {
  using O = detail::BuiltinObject;
  uint32_t base = 0;
  bool valid = !derived;
  if (detail::tagOf(parent) == detail::Tag::BuiltinObject) {
    const O type = static_cast<O>(detail::payloadOf(parent));
    valid = type == O::Object || type == O::Array || type == O::Map ||
            type == O::Set || type >= O::Uint8Array ||
            (type >= O::Error && type <= O::UriError);
    base = valid && type != O::Object ? builtinPrototype(type) : 0;
  } else if (derived) {
    base = functionPrototype(parent);
    valid = base != 0;
  }
  uint32_t level = 0;
  for (uint32_t at = base; at != 0 && level == 0; at = objectPayload(at)->parent)
    level = header(at)->reserved & detail::kLevelMask;
  if (!valid || level == detail::kLevelMask) {
    if (error_.message[0] == '\0')
      setError(detail::ErrorKind::TypeError, ErrorCode{252}, nullptr, 0);
    return false;
  }
  linkPrototype(prototype, base);
  header(prototype)->reserved |= static_cast<uint16_t>(
      detail::kIsPrototype | (level + (1U << detail::kLevelShift)));
  return true;
}

// Connects a class to its prototype, statics and parent class.
inline void Runtime::finishClass(Value function, uint32_t prototype,
                                 uint32_t statics, Value parent,
                                 bool derived) {
  functionPayload(function)->extra = statics;
  defineHidden(prototype, "constructor", 11, function);
  if (!derived)
    return;
  const uint32_t fields = requireFields(function);
  const uint32_t inherited = requireFields(parent);
  if (fields == 0 || !defineHidden(fields, " super", 6, parent))
    return;
  if (inherited != 0)
    linkPrototype(fields, inherited);
}

inline void Runtime::runFields(Value function, Value object) {
  const detail::FunctionPayload *data = functionPayload(function);
  if ((data->flags & detail::kHasFields) == 0 || error_.message[0] != '\0')
    return;
  const uint32_t fields = findOwn(data->home, " fields", 7);
  if (fields != 0)
    callValue(propertyPayload(fields)->value, object, nullptr, 0);
}

// Runs the constructor of a class on an object that has its final prototype
// already. A built-in parent class creates the real value, which then uses the
// object for its fields and prototype.
[[gnu::noinline]] inline Value Runtime::initialise(Value function,
                                                   uint32_t object,
                                                   const Value *args,
                                                   size_t argc) {
  const Value self = detail::boxed(detail::Tag::Object, object);
  const uint16_t flags = functionPayload(function)->flags;
  if ((flags & detail::kClass) == 0)
    return callValue(function, self, args, argc, true);
  const bool derived = (flags & detail::kDerived) != 0;
  if (!derived)
    runFields(function, self);
  if (error_.message[0] != '\0')
    return undefined();
  if ((flags & detail::kImplicitConstructor) == 0)
    return callValue(function,
                     derived ? detail::boxed(detail::Tag::Uninitialized,
                                             uint64_t(object) + 1U)
                             : self,
                     args, argc, true);
  if (!derived)
    return self;
  const Value result = constructParent(function, object, args, argc);
  if (error_.message[0] == '\0')
    runFields(function, result);
  return result;
}

inline Value Runtime::constructParent(Value function, uint32_t object,
                                      const Value *args, size_t argc) {
  const uint32_t link =
      findOwn(functionPayload(function)->extra, " super", 6);
  const Value parent = propertyPayload(link)->value;
  // Classes without a constructor of their own nest without any script call.
  if (parseDepth_ >= options_.maxParseDepth || nativeStackExhausted())
    return fail(ErrorCode{93});
  parseDepth_++;
  Value result = undefined();
  if (functionPrototype(parent) == 0) {
    if (error_.message[0] == '\0') // Replaced by Object.setPrototypeOf().
      setError(detail::ErrorKind::TypeError, ErrorCode{252}, nullptr, 0);
  } else if (functionPayload(parent) != nullptr) {
    result = initialise(parent, object, args, argc);
  } else if (detail::payloadOf(parent) ==
             static_cast<uint64_t>(detail::BuiltinObject::Object)) {
    result = detail::boxed(detail::Tag::Object, object);
  } else {
    result = callValue(parent, undefined(), args, argc);
    uint32_t *slot = extraSlot(result);
    if (slot != nullptr && *slot == 0)
      *slot = object;
    else if (error_.message[0] == '\0')
      setError(detail::ErrorKind::TypeError, ErrorCode{252}, nullptr, 0);
  }
  parseDepth_--;
  return result;
}

inline Value Runtime::superCall(const Value *args, size_t argc) {
  const Value function =
      detail::boxed(detail::Tag::Function, activeFunction_);
  const detail::FunctionPayload *data =
      callDepth_ != 0 ? functionPayload(function) : nullptr;
  if (data == nullptr || (data->flags & detail::kDerived) == 0 ||
      detail::tagOf(thisValue_) != detail::Tag::Uninitialized) {
    setError(ErrorCode{251}, nullptr, 0);
    return undefined();
  }
  const Value object = constructParent(
      function, static_cast<uint32_t>(detail::payloadOf(thisValue_) - 1U),
      args, argc);
  if (error_.message[0] != '\0')
    return undefined();
  thisValue_ = share(object);
  runFields(function, object);
  return object;
}

// Calls that only forward to another function can nest without any script in
// between, so they count as parser nesting.
[[gnu::noinline]] inline Value
Runtime::callBound(const detail::FunctionPayload &function, bool constructing,
                   const Value *args, size_t argc) {
  const detail::Capture *bound = functionCaptures(&function);
  const size_t leading = function.name.reserved - 2U;
  Value joined[kMaxArguments];
  if (leading + argc > kMaxArguments)
    return fail(ErrorCode{64});
  if (parseDepth_ >= options_.maxParseDepth || nativeStackExhausted())
    return fail(ErrorCode{93});
  if (leading > 0) {
    for (size_t i = 0; i < leading; i++)
      joined[i] = bound[i + 2U].value;
    for (size_t i = 0; i < argc; i++)
      joined[leading + i] = args[i];
    args = joined;
    argc += leading;
  }
  parseDepth_++;
  const Value result =
      constructing ? constructValue(bound[0].value, args, argc)
                   : callValue(bound[0].value, bound[1].value, args, argc);
  parseDepth_--;
  return result;
}

// Receives the arguments of `target.bind(self, ...)`. Binding a bound function
// again extends its arguments instead of adding another call level.
inline Value Runtime::bindFunction(Value target, const Value *args,
                                   size_t argc) {
  const detail::FunctionPayload *inner = functionPayload(target);
  if (inner != nullptr && (inner->flags & detail::kBoundFunction) == 0)
    inner = nullptr;
  const size_t kept = inner != nullptr ? inner->name.reserved : 2U;
  const size_t added = argc > 1 ? argc - 1U : 0;
  if (kept + added - 2U > kMaxArguments)
    return fail(ErrorCode{64});
  const Value result = makeFunction(0, 0, 0, nullptr, 0, detail::kBoundFunction,
                                    {}, kept + added);
  detail::FunctionPayload *function = functionPayload(result);
  if (function == nullptr)
    return undefined();
  detail::Capture *bound = functionCaptures(function);
  if (inner != nullptr) {
    for (size_t i = 0; i < kept; i++)
      bound[i].value = functionCaptures(inner)[i].value;
  } else {
    bound[0].value = share(target);
    bound[1].value = argc > 0 ? share(args[0]) : undefined();
  }
  for (size_t i = 0; i < added; i++)
    bound[kept + i].value = share(args[i + 1U]);
  return result;
}

// Copies the arguments first, because the function may change the array.
[[gnu::noinline]] inline Value Runtime::applyValue(Value function, Value self,
                                                   Value list) {
  const size_t count = arrayLength(list);
  if (count > kMaxArguments)
    return fail(ErrorCode{64});
  Value copied[kMaxArguments];
  for (size_t i = 0; i < count; i++)
    copied[i] = arrayAt(list, i);
  return callValue(function, self, copied, count);
}

[[gnu::noinline]] inline bool Runtime::bindPattern(uint32_t source,
                                 const detail::ParameterSpan &parameter,
                                 Value value, bool asyncBody) {
  Parser binder(*this, source, parameter.start,
                parameter.start + parameter.length, true, false, asyncBody);
  return binder.patternItem(value, Parser::PatternMode::Declare, true);
}

inline Value Runtime::callValue(Value function, Value receiver,
                                const Value *args, size_t argc,
                                bool constructing) {
  if (argc > options_.maxCallArguments) {
    return fail(ErrorCode{64});
  }
  if (detail::tagOf(function) != detail::Tag::Function)
    return callHost(function, receiver, args, argc);
  if (callDepth_ >= options_.maxCallDepth) {
    return fail(ErrorCode{93});
  }
  detail::FunctionPayload *functionData = functionPayload(function);
  if (functionData == nullptr) {
    return fail(ErrorCode{24});
  }
  if ((functionData->flags &
       (detail::kBoundFunction | detail::kClass)) != 0) {
    if ((functionData->flags & detail::kBoundFunction) != 0)
      return callBound(*functionData, false, args, argc);
    if (!constructing) {
      setError(detail::ErrorKind::TypeError, ErrorCode{249}, nullptr, 0);
      return undefined();
    }
  }
  const uint32_t sourceBlock = functionData->source;
  const char *source = sourceData(sourceBlock);
  const size_t length = sourceLength(sourceBlock);
  if (source == nullptr || functionData->bodyEnd < functionData->bodyStart ||
      functionData->bodyEnd > length) {
    return fail(ErrorCode{94});
  }

  const uint16_t savedBindingCount = bindingCount_;
  const uint16_t savedFrameBase = frameBase_;
  const uint16_t savedScopeDepth = scopeDepth_;
  const uint8_t savedParseDepth = parseDepth_;
  const uint32_t savedActiveSource = activeSource_;
  const uint32_t savedActiveFunction = activeFunction_;
  const Value savedThis = thisValue_;
  const Value *savedCallArguments = callArguments_;
  const size_t savedCallArgumentCount = callArgumentCount_;
  const bool async = (functionData->flags & detail::kAsyncFunction) != 0;
  const uint16_t savedRootCount = temporaryRootCount_;
  Value asyncPromise = undefined();
  if (async) {
    asyncPromise = makePromise();
    if (isUndefined(asyncPromise)) {
      return asyncPromise;
    }
    if (temporaryRootCount_ < options_.maxTemporaryRoots)
      temporaryRoots_[temporaryRootCount_++] = asyncPromise;
    else
      collectDepth_ = kNeverCollect;
  }
  frameBase_ = bindingCount_;
  scopeDepth_ = 0;
  parseDepth_ = 0;
  activeSource_ = sourceBlock;
  callArguments_ = args;
  callArgumentCount_ = argc;
  callDepth_++;
  activeFunction_ = offsetOf(function);
  const detail::Capture *captures = functionCaptures(functionData);
  const bool capturesThis =
      (functionData->flags & detail::kCapturesThis) != 0;
  if (capturesThis)
    thisValue_ = captures[0].value;
  else
    thisValue_ = (functionData->flags & detail::kArrowFunction) != 0
                     ? undefined()
                     : share(receiver);
  for (size_t i = capturesThis ? 1U : 0U; i < functionData->name.reserved;
       i++) {
    const detail::ParameterSpan &name = captures[i].name;
    if (!pushBinding(NameRef{source + name.start, name.length, sourceBlock},
                     captures[i].value, static_cast<uint8_t>(name.reserved)))
      break;
  }
  if (functionData->name.length > 0 &&
      (functionData->flags & detail::kNoSelfName) == 0 &&
      error_.message[0] == '\0') {
    pushBinding(NameRef{source + functionData->name.start,
                        functionData->name.length, sourceBlock},
                function, 1U);
  }
  scopeDepth_ = 1; // Parameters and locals may reuse the function's own name.
  for (size_t i = 0;
       i < functionData->parameterCount && error_.message[0] == '\0'; i++) {
    const detail::ParameterSpan &parameter =
        functionParameters(functionData)[i];
    Value parameterValue = i < argc ? args[i] : undefined();
    if ((parameter.reserved & detail::kRestParameter) != 0) {
      parameterValue = makeArray(argc > i ? argc - i : 0);
      for (size_t argumentIndex = i;
           argumentIndex < argc && error_.message[0] == '\0';
           argumentIndex++) {
        arrayPush(parameterValue, args[argumentIndex]);
      }
    }
    if ((parameter.reserved & detail::kPlainParameter) != 0)
      pushBinding(
          NameRef{source + parameter.start, parameter.length, sourceBlock},
          parameterValue, 0);
    else
      bindPattern(sourceBlock, parameter, parameterValue, async);
  }

  Value result = undefined();
  if (error_.message[0] == '\0') {
    Parser parser(*this, sourceBlock, functionData->bodyStart,
                  functionData->bodyEnd, true, false, async);
    if ((functionData->flags & detail::kExpressionBody) != 0) {
      result = parser.expression(true);
    } else if ((functionData->flags & detail::kFields) != 0) {
      Parser::ClassParts parts;
      parser.classMembers((functionData->flags & detail::kStaticFields) != 0
                              ? Parser::ClassPass::StaticFields
                              : Parser::ClassPass::InstanceFields,
                          parts);
    } else {
      parser.hoistFunction(*functionData);
      Parser::Flow flow = parser.program(true);
      if (flow.kind == Parser::FlowKind::Return) {
        result = flow.value;
      }
    }
  }
  if (constructing && !isObjectLike(result)) {
    result = thisValue_;
    if (detail::isInternal(result)) { // super() was never called.
      result = undefined();
      if (error_.message[0] == '\0')
        setError(detail::ErrorKind::ReferenceError, ErrorCode{248}, nullptr, 0);
    }
  }
  thisValue_ = savedThis;
  activeFunction_ = savedActiveFunction;
  bindingCount_ = savedBindingCount;
  frameBase_ = savedFrameBase;
  scopeDepth_ = savedScopeDepth;
  parseDepth_ = savedParseDepth;
  activeSource_ = savedActiveSource;
  callArguments_ = savedCallArguments;
  callArgumentCount_ = savedCallArgumentCount;
  callDepth_--;
  temporaryRootCount_ = savedRootCount;
  if (async) {
    if (error_.message[0] != '\0') {
      adoptPromise(asyncPromise, takeFailure(), true);
    } else {
      adoptPromise(asyncPromise, result, false);
    }
    return asyncPromise;
  }
  return result;
}

inline Value Runtime::callBuiltin(detail::BuiltinFunction function,
                                  Value receiver, const Value *args,
                                  size_t argc) {
  using B = detail::BuiltinFunction;
  auto argument = [this, args, argc](size_t index) {
    return index < argc ? args[index] : undefined();
  };
  auto requireReceiver = [this, receiver](detail::Tag tag, ErrorCode code) {
    if (detail::tagOf(receiver) != tag) {
      setError(detail::ErrorKind::TypeError, code, nullptr, 0);
      return false;
    }
    return true;
  };
  auto normalizedIndex = [](double raw, size_t length, bool end) {
    if (std::isnan(raw))
      return size_t(0);
    if (!std::isfinite(raw))
      return raw < 0 ? size_t(0) : length;
    if (raw <= static_cast<double>(INT64_MIN))
      return size_t(0);
    if (raw >= static_cast<double>(INT64_MAX))
      return length;
    int64_t index = static_cast<int64_t>(raw);
    if (index < 0)
      index += static_cast<int64_t>(length);
    if (index < 0)
      index = 0;
    if (index > static_cast<int64_t>(length))
      index = static_cast<int64_t>(length);
    (void)end;
    return static_cast<size_t>(index);
  };

  if (function >= B::ArrayPush && function <= B::ArrayFlatMap &&
      isProxy(receiver))
    return callOnProxy(function, receiver, args, argc);

  switch (function) {
  case B::Require:
    if (argc != 1)
      return fail(ErrorCode{234});
    return requireModule(argument(0), activeSource_);
  case B::SetConstructor: {
    Value set = makeSet();
    if (isUndefined(argument(0)) ||
        detail::tagOf(argument(0)) == detail::Tag::Null)
      return set;
    const Value source = listOf(argument(0));
    size_t length = 0;
    sequenceLength(source, &length);
    for (size_t i = 0; i < length; i++)
      collectionPush(set, sequenceAt(source, i), true);
    return set;
  }
  case B::ParseInt: {
    Value textValue = toStringValue(argument(0));
    const StringView text = stringView(textValue);
    int base = argc > 1 ? detail::toInt32(toNumber(argument(1))) : 0;
    size_t at = 0;
    while (at < text.size &&
           std::isspace(static_cast<unsigned char>(text.data[at])))
      at++;
    const bool negative = at < text.size && text.data[at] == '-';
    if (at < text.size && (negative || text.data[at] == '+'))
      at++;
    if (at + 1U < text.size && text.data[at] == '0') {
      const char prefix = static_cast<char>(text.data[at + 1U] | 0x20);
      if ((prefix == 'x' && (base == 0 || base == 16)) ||
          (prefix == 'b' && base == 0)) { // 0b goes beyond JavaScript.
        base = prefix == 'x' ? 16 : 2;
        at += 2U;
      }
    }
    if (base == 0)
      base = 10;
    double parsed = 0;
    const size_t digits = at;
    for (; at < text.size && base >= 2 && base <= 36; at++) {
      const char c = text.data[at];
      const char lower = static_cast<char>(c | 0x20);
      const int digit = c >= '0' && c <= '9'           ? c - '0'
                        : lower >= 'a' && lower <= 'z' ? lower - 'a' + 10
                                                       : 36;
      if (digit >= base)
        break;
      parsed = parsed * base + digit;
    }
    return at == digits ? detail::boxed(detail::Tag::NumberNaN)
                        : number(negative ? -parsed : parsed);
  }
  case B::ParseFloat: {
    Value textValue = toStringValue(argument(0));
    const StringView text = stringView(textValue);
    char *end = nullptr;
    const double parsed = std::strtod(text.data, &end);
    return end == text.data ? detail::boxed(detail::Tag::NumberNaN)
                            : number(parsed);
  }
  case B::IsNaN:
    return boolean(std::isnan(toNumber(argument(0))));
  case B::IsFinite:
    return boolean(std::isfinite(toNumber(argument(0))));
  case B::SymbolFor:
    return concatenate(makeString("\xFF"), argument(0));
  case B::MathAbs:
    return number(std::fabs(toNumber(argument(0))));
  case B::MathFloor:
    return number(std::floor(toNumber(argument(0))));
  case B::MathCeil:
    return number(std::ceil(toNumber(argument(0))));
  case B::MathRound:
    return number(std::round(toNumber(argument(0))));
  case B::MathTrunc:
    return number(std::trunc(toNumber(argument(0))));
  case B::MathSqrt:
    return number(std::sqrt(toNumber(argument(0))));
  case B::MathSin:
    return number(std::sin(toNumber(argument(0))));
  case B::MathCos:
    return number(std::cos(toNumber(argument(0))));
  case B::MathTan:
    return number(std::tan(toNumber(argument(0))));
  case B::MathLog:
    return number(std::log(toNumber(argument(0))));
  case B::MathLog10:
    return number(std::log10(toNumber(argument(0))));
  case B::MathAsin:
    return number(std::asin(toNumber(argument(0))));
  case B::MathExp:
    return number(std::exp(toNumber(argument(0))));
  case B::MathAtan2:
    return number(std::atan2(toNumber(argument(0)), toNumber(argument(1))));
  case B::MathPow:
    return number(std::pow(toNumber(argument(0)), toNumber(argument(1))));
  case B::MathMin:
  case B::MathMax: {
    if (argc == 0) {
      return number(function == B::MathMin
                        ? std::numeric_limits<double>::infinity()
                        : -std::numeric_limits<double>::infinity());
    }
    double result = toNumber(args[0]);
    for (size_t i = 1; i < argc; i++) {
      const double next = toNumber(args[i]);
      result = function == B::MathMin ? std::fmin(result, next)
                                      : std::fmax(result, next);
    }
    return number(result);
  }
  case B::MathRandom:
    randomState_ ^= randomState_ << 13U;
    randomState_ ^= randomState_ >> 17U;
    randomState_ ^= randomState_ << 5U;
    return number(static_cast<double>(randomState_) /
                  static_cast<double>(UINT32_MAX));
  case B::JsonParse:
    if (!isString(argument(0)))
      return fail(ErrorCode{97});
    if (options_.jsonParse != nullptr) {
      return options_.jsonParse(*this, stringView(argument(0)),
                                options_.jsonUserData);
    }
#if defined(POCKETINKJS_DISABLE_BUILTIN_JSON_PARSER)
    return fail(ErrorCode{36});
#else
    return jsonParse(stringView(argument(0)));
#endif
  case B::JsonStringify:
    return jsonStringify(argument(0));
  case B::DateNow:
    return number(static_cast<double>(nowMilliseconds()));
  case B::DateUtc: {
    if (argc < 2) {
      return detail::boxed(detail::Tag::NumberNaN);
    }
    for (size_t i = 0; i < argc && i < 7; i++) {
      const double field = toNumber(args[i]);
      if (!std::isfinite(field) || std::fabs(field) > 1000000.0) {
        return detail::boxed(detail::Tag::NumberNaN);
      }
    }
    const int year = static_cast<int>(toNumber(argument(0)));
    const int monthZero = static_cast<int>(toNumber(argument(1)));
    const int day = argc > 2 ? static_cast<int>(toNumber(argument(2))) : 1;
    const int hour = argc > 3 ? static_cast<int>(toNumber(argument(3))) : 0;
    const int minute = argc > 4 ? static_cast<int>(toNumber(argument(4))) : 0;
    const int second = argc > 5 ? static_cast<int>(toNumber(argument(5))) : 0;
    const int millisecond =
        argc > 6 ? static_cast<int>(toNumber(argument(6))) : 0;
    int adjustedYear = year + monthZero / 12;
    int adjustedMonth = monthZero % 12;
    if (adjustedMonth < 0) {
      adjustedMonth += 12;
      adjustedYear--;
    }
    const int64_t days =
        daysFromCivil(adjustedYear, static_cast<unsigned>(adjustedMonth + 1), 1) +
        day - 1;
    return number(static_cast<double>(days * INT64_C(86400000) +
                                      int64_t(hour) * 3600000 +
                                      int64_t(minute) * 60000 +
                                      int64_t(second) * 1000 + millisecond));
  }
  case B::DateParse: {
    if (!isString(argument(0)))
      return detail::boxed(detail::Tag::NumberNaN);
    const StringView text = stringView(argument(0));
    int year = 0, month = 0, day = 0, hour = 0, minute = 0, second = 0,
        milliseconds = 0;
    const int fields = std::sscanf(text.data, "%d-%d-%dT%d:%d:%d.%d", &year,
                                   &month, &day, &hour, &minute, &second,
                                   &milliseconds);
    if (fields < 3) {
      return detail::boxed(detail::Tag::NumberNaN);
    }
    const int64_t total = daysFromCivil(year, static_cast<unsigned>(month),
                                        static_cast<unsigned>(day)) *
                              INT64_C(86400000) +
                          int64_t(hour) * 3600000 + int64_t(minute) * 60000 +
                          int64_t(second) * 1000 + milliseconds;
    return number(static_cast<double>(total));
  }
  case B::DateToIsoString:
    return isoDate(toNumber(argument(0)));
  case B::DateCall:
    return isoDate(static_cast<double>(nowMilliseconds()));
  case B::ArrayIsArray:
    return boolean(detail::tagOf(proxyTarget(argument(0))) ==
                   detail::Tag::Array);
  case B::ArrayFrom: {
    // An object may also just have a length, as in {length: 3}.
    const bool items =
        detail::tagOf(argument(0)) != detail::Tag::Object ||
        isCallable(getProperty(argument(0), "\xFFiterator", 9));
    const Value source = items ? listOf(argument(0)) : argument(0);
    size_t length = 0;
    if (error_.message[0] != '\0')
      return undefined();
    if (!items) {
      const Value count = getProperty(source, "length", 6);
      if (!isUndefined(count) && !lengthArgument(count, &length))
        return undefined();
    } else {
      sequenceLength(source, &length);
    }
    Value result = makeArray(length);
    for (size_t i = 0; i < length && error_.message[0] == '\0'; i++) {
      const Value index = number(static_cast<double>(i));
      Value item = items ? sequenceAt(source, i)
                         : getFrom(source, index, source);
      if (isCallable(argument(1))) {
        const Value mapperArgs[2] = {item, index};
        item = callValue(argument(1), argument(2), mapperArgs, 2);
      }
      arrayPush(result, item);
    }
    return result;
  }
  case B::TypedArrayFrom:
  case B::TypedArrayOf: {
    // The type is the constructor that this was called on.
    const auto type =
        detail::tagOf(receiver) == detail::Tag::BuiltinObject
            ? static_cast<detail::BuiltinObject>(detail::payloadOf(receiver))
            : detail::BuiltinObject::Uint8Array;
    const bool listed = function == B::TypedArrayOf;
    const Value source = listed ? undefined() : listOf(argument(0));
    const Value mapper = listed ? undefined() : argument(1);
    size_t length = argc;
    if (type < detail::BuiltinObject::Uint8Array ||
        (!listed && !sequenceLength(source, &length)))
      return fail(ErrorCode{246});
    if (!isUndefined(mapper) && !isCallable(mapper))
      return fail(ErrorCode{111});
    const Value result = makeTypedArray(type, length);
    for (size_t i = 0; i < length && error_.message[0] == '\0'; i++) {
      Value item = listed ? args[i] : sequenceAt(source, i);
      if (isCallable(mapper)) {
        Value mapperArgs[2] = {item, number(static_cast<double>(i))};
        item = callValue(mapper, undefined(), mapperArgs, 2);
      }
      typedArraySet(result, i, item);
    }
    return result;
  }
  case B::TypedArraySet: {
    if (!requireReceiver(detail::Tag::TypedArray, ErrorCode{107}))
      return undefined();
    const Value source = argument(0);
    const size_t room = typedArrayLength(receiver);
    size_t length = 0;
    size_t begin = 0;
    if (!sequenceLength(source, &length))
      return fail(ErrorCode{246});
    if (argc > 1 && !lengthArgument(args[1], &begin))
      return undefined();
    if (begin > room || length > room - begin)
      return fail(ErrorCode{89});
    if (typedArrayPayload(source) != nullptr &&
        elementType(source) == elementType(receiver)) {
      const uint8_t shift = detail::elementShift(elementType(source));
      std::memmove(typedArrayData(receiver) + (begin << shift),
                   typedArrayData(source), length << shift);
      return undefined();
    }
    for (size_t i = 0; i < length; i++)
      typedArraySet(receiver, begin + i, sequenceAt(source, i));
    return undefined();
  }
  case B::TypedArraySlice:
  case B::TypedArraySubarray:
  case B::TypedArrayFill: {
    if (!requireReceiver(detail::Tag::TypedArray, ErrorCode{107}))
      return undefined();
    const auto type = elementType(receiver);
    const uint8_t shift = detail::elementShift(type);
    const size_t length = typedArrayPayload(receiver)->length;
    const size_t first = function == B::TypedArrayFill ? 1U : 0U;
    const size_t begin =
        normalizedIndex(argc > first ? toNumber(args[first]) : 0, length, false);
    size_t end = isUndefined(argument(first + 1U))
                     ? length
                     : normalizedIndex(toNumber(args[first + 1U]), length, true);
    if (end < begin)
      end = begin;
    if (function == B::TypedArraySubarray)
      return makeArrayView(type, receiver, begin << shift, end - begin);
    const Value result = function == B::TypedArrayFill
                             ? receiver
                             : makeTypedArray(type, end - begin);
    if (end == begin || error_.message[0] != '\0')
      return result;
    uint8_t *data = typedArrayData(receiver) + (begin << shift);
    if (function == B::TypedArraySlice) {
      std::memcpy(typedArrayData(result), data, (end - begin) << shift);
    } else if (typedArraySet(receiver, begin, argument(0))) {
      for (size_t i = 1; i < end - begin; i++)
        std::memcpy(data + (i << shift), data, size_t(1) << shift);
    }
    return result;
  }
  case B::MapGet:
  case B::MapHas:
  case B::MapDelete: {
    if (!requireReceiver(detail::Tag::Map, ErrorCode{107}))
      return undefined();
    Value key = argument(0);
    const uint32_t found = findEntry(receiver, &key);
    if (function == B::MapDelete && found != 0)
      unlinkProperty(isWeak(receiver) ? fieldsOf(key) : offsetOf(receiver),
                     found);
    if (function != B::MapGet)
      return boolean(found != 0);
    return found != 0 ? propertyPayload(found)->value : undefined();
  }
  case B::MapSet:
    if (!requireReceiver(detail::Tag::Map, ErrorCode{107}))
      return undefined();
    mapSet(receiver, argument(0), argument(1));
    return receiver;
  case B::MapAdd: // WeakSet
    if (!requireReceiver(detail::Tag::Map, ErrorCode{107}))
      return undefined();
    mapSet(receiver, argument(0), boolean(true));
    return receiver;
  case B::MapClear: {
    if (!requireReceiver(detail::Tag::Map, ErrorCode{107}))
      return undefined();
    const uint32_t offset =
        static_cast<uint32_t>(detail::payloadOf(receiver));
    auto *map = static_cast<detail::ObjectPayload *>(payload(offset));
    uint32_t property = map->firstProperty;
    map->firstProperty = 0;
    while (property != 0 &&
           validOffset(property, detail::BlockKind::Property)) {
      propertyPayload(property)->key = 0;
      property = propertyPayload(property)->next;
    }
    return undefined();
  }
  case B::MapKeys:
  case B::MapValues:
  case B::MapEntries: {
    if (!requireReceiver(detail::Tag::Map, ErrorCode{107}))
      return undefined();
    Value result = makeArray(objectPropertyCount(receiver));
    uint32_t cursor = 0;
    Value key;
    Value item;
    while (error_.message[0] == '\0' &&
           nextProperty(receiver, cursor, &key, &item)) {
      Value value = function == B::MapKeys ? key : item;
      if (function == B::MapEntries) {
        value = makeArray(2);
        arrayPush(value, key);
        arrayPush(value, item);
      }
      arrayPush(result, value);
    }
    return iterator(result);
  }
  case B::MapForEach: {
    if (!requireReceiver(detail::Tag::Map, ErrorCode{107}) ||
        !isCallable(argument(0)))
      return fail(ErrorCode{111});
    const Value entries =
        callBuiltin(B::MapEntries, receiver, nullptr, 0);
    for (size_t i = 0;
         i < arrayLength(entries) && error_.message[0] == '\0'; i++) {
      const Value entry = arrayAt(entries, i);
      Value callbackArgs[3] = {arrayAt(entry, 1), arrayAt(entry, 0), receiver};
      callValue(argument(0), argument(1), callbackArgs, 3);
    }
    return undefined();
  }
  case B::ProcessCwd:
    return processCwd();
  case B::ProcessNextTick: {
    if (!isCallable(argument(0)))
      return fail(ErrorCode{111});
    const Value list = argc > 1 ? makeArray(argc - 1U) : undefined();
    for (size_t i = 1; i < argc; i++)
      arrayPush(list, args[i]);
    // null: there is no child promise.
    addReaction(list, argument(0), undefined(), null(), detail::kNextTickJob);
    return undefined();
  }
  case B::ObjectKeys:
  case B::ObjectValues:
  case B::ObjectEntries: {
    Value object = plain(argument(0), function != B::ObjectKeys);
    size_t length = 0;
    if (sequenceLength(object, &length)) {
      const Value elements = makeObject();
      copyObjectProperties(elements, object);
      object = elements;
    }
    if (detail::tagOf(object) != detail::Tag::Object) {
      // Functions and errors list the fields that scripts gave them.
      if (detail::tagOf(object) != detail::Tag::Function &&
          detail::tagOf(object) != detail::Tag::Error)
        return fail(ErrorCode{10});
      if (fieldsOf(object) == 0)
        return makeArray();
      object = detail::boxed(detail::Tag::Object, fieldsOf(object));
    }
    Value result = makeArray();
    uint32_t cursor = 0;
    Value key;
    Value item;
    while (error_.message[0] == '\0' &&
           nextProperty(object, cursor, &key, &item)) {
      if (function == B::ObjectEntries) {
        Value entry = makeArray(2);
        arrayPush(entry, key);
        arrayPush(entry, item);
        arrayPush(result, entry);
      } else {
        arrayPush(result, function == B::ObjectKeys ? key : item);
      }
    }
    return result;
  }
  case B::ObjectAssign: {
    const Value target = argument(0);
    if (!isObjectLike(target) || requireFields(target) == 0)
      return error_.message[0] != '\0' ? undefined() : fail(ErrorCode{99});
    for (size_t i = 1; i < argc; i++) {
      const Value source = plain(args[i]);
      uint32_t cursor = 0;
      Value key;
      Value item;
      while (error_.message[0] == '\0' &&
             detail::tagOf(source) == detail::Tag::Object &&
             nextProperty(source, cursor, &key, &item))
        setFrom(target, key, item, target); // Runs setters.
    }
    return target;
  }
  case B::ObjectHasOwn: {
    const Value key = toStringValue(argument(1));
    return boolean(ownProperty(argument(0), key) != Own::None);
  }
  case B::ObjectFromEntries: {
    const Value entries = listOf(argument(0));
    if (error_.message[0] != '\0')
      return undefined();
    Value result = makeObject();
    for (size_t i = 0; i < arrayLength(entries); i++) {
      const Value entry = arrayAt(entries, i);
      if (detail::tagOf(entry) != detail::Tag::Array ||
          arrayLength(entry) < 2) {
        return fail(ErrorCode{101});
      }
      Value key = toStringValue(arrayAt(entry, 0));
      const StringView text = stringView(key);
      objectSet(result, text.data, text.size, arrayAt(entry, 1));
    }
    return result;
  }
  case B::ObjectDefineProperty: {
    defineProperty(argument(0), argument(1), argument(2));
    return argument(0);
  }
  case B::ObjectFreeze:
    return argument(0); // Writes are not checked, so the object stays open.
  case B::ProxyRevocable: {
    const Value result = makeObject();
    const Value proxy =
        callValue(detail::boxed(
                      detail::Tag::BuiltinObject,
                      static_cast<uint8_t>(detail::BuiltinObject::Proxy)),
                  undefined(), args, argc);
    const Value bound[2] = {undefined(), proxy};
    const Value revoke = detail::boxed(
        detail::Tag::BuiltinFunction, static_cast<uint16_t>(B::ProxyRevoke));
    objectSet(result, "proxy", proxy);
    objectSet(result, "revoke", bindFunction(revoke, bound, 2));
    return error_.message[0] == '\0' ? result : undefined();
  }
  case B::ProxyRevoke:
    if (isProxy(argument(0)))
      static_cast<detail::ProxyPayload *>(payload(offsetOf(argument(0))))
          ->handler = 0;
    return undefined();
  case B::ReflectGet:
  case B::ReflectSet:
  case B::ReflectHas:
  case B::ReflectDeleteProperty:
  case B::ReflectOwnKeys:
  case B::ReflectDefineProperty: {
    const Value target = argument(0);
    if (!isObjectLike(target)) {
      setError(detail::ErrorKind::TypeError, ErrorCode{231}, nullptr, 0);
      return undefined();
    }
    if (function == B::ReflectGet)
      return getFrom(target, argument(1), argc > 2 ? args[2] : target);
    if (function == B::ReflectOwnKeys)
      return ownKeys(target, true, true);
    return boolean(function == B::ReflectHas ? hasIndex(target, argument(1))
                   : function == B::ReflectDeleteProperty
                       ? deleteFrom(target, argument(1))
                   : function == B::ReflectDefineProperty
                       ? defineProperty(target, argument(1), argument(2))
                       : setFrom(target, argument(1), argument(2),
                                 argc > 3 ? args[3] : target));
  }
  case B::ReflectApply:
    return applyValue(argument(0), argument(1), plain(argument(2)));
  case B::ReflectConstruct: {
    const Value list = plain(argument(1));
    if (arrayLength(list) > kMaxArguments)
      return fail(ErrorCode{64});
    Value copied[kMaxArguments];
    for (size_t i = 0; i < arrayLength(list); i++)
      copied[i] = arrayAt(list, i);
    const Value created = constructValue(argument(0), copied, arrayLength(list));
    // The third argument is the class that was meant to be created.
    if (argc > 2 && isObjectLike(created))
      setPrototype(created, getProperty(args[2], "prototype", 9));
    return created;
  }
  case B::ObjectIsExtensible:
    return boolean(isObjectLike(argument(0)));
  case B::ObjectIs: {
    const double left = toNumber(argument(0));
    const double right = toNumber(argument(1));
    if (!isNumber(argument(0)) || !isNumber(argument(1)))
      return boolean(strictEqual(argument(0), argument(1)));
    return boolean((std::isnan(left) && std::isnan(right)) ||
                   (left == right && std::signbit(left) == std::signbit(right)));
  }
  case B::ObjectGetOwnPropertyDescriptor: {
    const Value target = argument(0);
    const Value key = toStringValue(argument(1));
    const StringView name = stringView(key);
    if (isProxy(target)) {
      Value about;
      if (trap(offsetOf(target), "getOwnPropertyDescriptor", &key, 1, &about))
        return about;
      const Value inner[2] = {
          blockValue(proxyPayload(offsetOf(target)).target), key};
      return callBuiltin(function, undefined(), inner, 2);
    }
    if (!hasOwn(target, name))
      return undefined();
    const uint32_t fields = fieldsOf(target);
    const uint32_t found =
        fields != 0 ? findOwn(fields, name.data, name.size) : 0;
    const Value stored =
        found != 0 ? propertyPayload(found)->value : undefined();
    bool visible = found != 0 && header(found)->reserved == 0;
    const Value result = makeObject();
    if (detail::tagOf(stored) == detail::Tag::Accessor) {
      const auto accessor =
          *static_cast<const detail::AccessorPayload *>(payload(offsetOf(stored)));
      objectSet(result, "get", accessor.getter);
      objectSet(result, "set", accessor.setter);
    } else {
      if (found == 0)
        hasElement(target, name, &visible);
      objectSet(result, "value",
                visible && found == 0
                    ? sequenceAt(target, static_cast<size_t>(toNumber(key)))
                    : getProperty(target, name.data, name.size));
      objectSet(result, "writable", boolean(true));
    }
    objectSet(result, "enumerable", boolean(visible));
    objectSet(result, "configurable", boolean(true));
    return error_.message[0] == '\0' ? result : undefined();
  }
  case B::ObjectGetOwnPropertyDescriptors: {
    const Value keys = ownKeys(argument(0), true, true);
    const Value result = makeObject();
    for (size_t i = 0; i < arrayLength(keys); i++) {
      const Value one[2] = {argument(0), arrayAt(keys, i)};
      const StringView name = stringView(one[1]);
      objectSet(result, name.data, name.size,
                callBuiltin(B::ObjectGetOwnPropertyDescriptor, undefined(), one,
                            2));
    }
    return result;
  }
  case B::ObjectCreate:
  case B::ObjectDefineProperties: {
    Value target = argument(0);
    if (function == B::ObjectCreate) {
      target = makeObject();
      if (isUndefined(target) || !setPrototype(target, argument(0)))
        return undefined();
    }
    const Value descriptors = argument(1);
    if (isUndefined(descriptors))
      return target;
    const Value keys = ownKeys(descriptors, true, true);
    for (size_t i = 0; i < arrayLength(keys) && error_.message[0] == '\0'; i++)
      defineProperty(target, arrayAt(keys, i),
                     getFrom(descriptors, arrayAt(keys, i), descriptors));
    return target;
  }
  case B::ObjectGetPrototypeOf: {
    // The parent of a class is a function, not the object with its fields.
    const uint32_t fields = fieldsOf(argument(0));
    const uint32_t parent =
        detail::tagOf(argument(0)) == detail::Tag::Function && fields != 0
            ? findOwn(fields, " super", 6)
            : 0;
    if (parent != 0)
      return propertyPayload(parent)->value;
    const uint32_t prototype = prototypeOf(argument(0));
    return prototype != 0 ? detail::boxed(detail::Tag::Object, prototype)
                          : null();
  }
  case B::ObjectSetPrototypeOf:
    if (isObjectLike(argument(0)))
      setPrototype(proxyTarget(argument(0)), argument(1));
    return argument(0);
  case B::ObjectGetOwnPropertyNames:
  case B::ObjectGetOwnPropertySymbols:
    return ownKeys(argument(0), function == B::ObjectGetOwnPropertyNames,
                   function == B::ObjectGetOwnPropertySymbols);
  case B::ObjectHasOwnProperty:
    return boolean(ownProperty(receiver, toStringValue(argument(0))) !=
                   Own::None);
  case B::ObjectPropertyIsEnumerable:
    return boolean(ownProperty(receiver, toStringValue(argument(0))) ==
                   Own::Enumerable);
  case B::ObjectIsPrototypeOf: {
    const uint32_t own = fieldsOf(receiver);
    uint32_t at = own != 0 && isObjectLike(argument(0))
                      ? prototypeOf(argument(0))
                      : 0;
    while (at != 0 && at != own)
      at = prototypeOf(detail::boxed(detail::Tag::Object, at));
    return boolean(at != 0);
  }
  case B::ObjectToString: {
    const char *name =
        detail::builtinName(builtinType(proxyTarget(receiver)));
    if (isUndefined(receiver))
      name = "Undefined";
    else if (detail::tagOf(receiver) == detail::Tag::Null)
      name = "Null";
    char text[24];
    const int length = std::snprintf(text, sizeof(text), "[object %s]", name);
    return makeString(text, length > 0 ? static_cast<size_t>(length) : 0);
  }
  case B::ObjectValueOf:
    return receiver;
  case B::ValueToString:
    return formatValue(receiver);
  case B::FunctionCall:
  case B::FunctionApply: {
    const Value list = plain(argument(1));
    const bool none = isUndefined(list) ||
                      detail::tagOf(list) == detail::Tag::Null;
    if (function == B::FunctionApply && !none &&
        detail::tagOf(list) != detail::Tag::Array)
      return fail(ErrorCode{246});
    if (parseDepth_ >= options_.maxParseDepth || nativeStackExhausted())
      return fail(ErrorCode{93});
    parseDepth_++;
    Value result;
    if (function == B::FunctionApply && !none)
      result = applyValue(receiver, argument(0), list);
    else
      result = callValue(receiver, argument(0),
                         function == B::FunctionCall && argc > 1 ? args + 1
                                                                 : nullptr,
                         function == B::FunctionCall && argc > 1 ? argc - 1U
                                                                 : 0);
    parseDepth_--;
    return result;
  }
  case B::FunctionBind:
    if (!isCallable(receiver))
      return fail(ErrorCode{111});
    return bindFunction(receiver, args, argc);
  case B::ArrayPush: {
    if (!requireReceiver(detail::Tag::Array, ErrorCode{102}))
      return undefined();
    for (size_t i = 0; i < argc; i++)
      arrayPush(receiver, args[i]);
    return number(static_cast<double>(arrayLength(receiver)));
  }
  case B::ArrayPop: {
    if (!requireReceiver(detail::Tag::Array, ErrorCode{103}))
      return undefined();
    Value removed = undefined();
    const size_t length = arrayLength(receiver);
    if (length > 0)
      collectionRemoveAt(receiver, length - 1U, &removed);
    return removed;
  }
  case B::ArrayShift: {
    if (!requireReceiver(detail::Tag::Array, ErrorCode{104}))
      return undefined();
    Value removed = undefined();
    collectionRemoveAt(receiver, 0, &removed);
    return removed;
  }
  case B::ArrayUnshift: {
    if (!requireReceiver(detail::Tag::Array,
                         ErrorCode{105}))
      return undefined();
    const size_t oldLength = arrayLength(receiver);
    if (argc == 0) // An empty array has no storage to write to.
      return number(static_cast<double>(oldLength));
    if (!reserveCollection(receiver, oldLength + argc))
      return undefined();
    detail::CollectionPayload *owner = collection(receiver);
    detail::ValuesPayload *values = valuesPayload(owner->values);
    Value *items = valuesData(values);
    std::memmove(items + argc, items, oldLength * sizeof(Value));
    for (size_t i = 0; i < argc; i++)
      items[i] = share(args[i]);
    values->length = static_cast<uint32_t>(oldLength + argc);
    return number(static_cast<double>(values->length));
  }
  case B::ArraySlice: {
    if (!requireReceiver(detail::Tag::Array, ErrorCode{106}))
      return undefined();
    const size_t length = arrayLength(receiver);
    size_t begin = argc > 0 ? normalizedIndex(toNumber(args[0]), length, false) : 0;
    size_t end = argc > 1 ? normalizedIndex(toNumber(args[1]), length, true) : length;
    if (end < begin)
      end = begin;
    Value result = makeArray(end - begin);
    for (size_t i = begin; i < end; i++)
      arrayPush(result, arrayAt(receiver, i));
    return result;
  }
  case B::ArrayIndexOf:
  case B::ArrayIncludes:
  case B::SetHas: {
    const bool isSetMethod = function == B::SetHas;
    if (!requireReceiver(isSetMethod ? detail::Tag::Set : detail::Tag::Array,
                         ErrorCode{107}))
      return undefined();
    int found = -1;
    for (size_t i = 0; i < arrayLength(receiver); i++) {
      if (strictEqual(arrayAt(receiver, i), argument(0))) {
        found = static_cast<int>(i);
        break;
      }
    }
    return function == B::ArrayIndexOf ? number(found) : boolean(found >= 0);
  }
  case B::ArrayJoin: {
    if (!requireReceiver(detail::Tag::Array, ErrorCode{108}))
      return undefined();
    Value separatorValue = argc > 0 ? toStringValue(args[0]) : makeString(",");
    const StringView separator = stringView(separatorValue);
    // A toString() of the script's own runs first, on a copy of the array.
    Value items = receiver;
    for (size_t i = 0; i < arrayLength(items); i++) {
      const Value item = arrayAt(items, i);
      const uint32_t fields = fieldsOf(item);
      if (fields == 0 || findInherited(fields, "toString", 8) == 0)
        continue;
      if (items.bits == receiver.bits) {
        items = makeArray(arrayLength(receiver));
        for (size_t n = 0; n < arrayLength(receiver); n++)
          arrayPush(items, arrayAt(receiver, n));
      }
      const Value text = toStringValue(item);
      if (error_.message[0] != '\0' || !arraySet(items, i, text))
        return undefined();
    }
    const size_t count = arrayLength(items);
    size_t total = 0;
    for (size_t i = 0; i < count; i++) {
      if (i > 0)
        total += separator.size;
      total += formatDepth(arrayAt(items, i), nullptr, 0, 1);
    }
    char *out = nullptr;
    Value result = makeStringBuffer(total, &out);
    size_t at = 0;
    for (size_t i = 0; out != nullptr && i < count; i++) {
      if (i > 0) {
        std::memcpy(out + at, separator.data, separator.size);
        at += separator.size;
      }
      at += formatDepth(arrayAt(items, i), out + at, total - at + 1U, 1);
    }
    return result;
  }
  case B::ArrayConcat: {
    if (!requireReceiver(detail::Tag::Array, ErrorCode{109}))
      return undefined();
    Value result = makeArray(arrayLength(receiver));
    for (size_t i = 0; i < arrayLength(receiver); i++)
      arrayPush(result, arrayAt(receiver, i));
    for (size_t i = 0; i < argc; i++) {
      const Value list = plain(args[i]);
      if (detail::tagOf(list) == detail::Tag::Array) {
        for (size_t n = 0; n < arrayLength(list); n++)
          arrayPush(result, arrayAt(list, n));
      } else {
        arrayPush(result, args[i]);
      }
    }
    return result;
  }
  case B::ArrayForEach:
  case B::ArrayMap:
  case B::ArrayFilter:
  case B::ArrayFind:
  case B::ArraySome:
  case B::ArrayEvery:
  case B::SetForEach: {
    const bool setMethod = function == B::SetForEach;
    if (!requireReceiver(setMethod ? detail::Tag::Set : detail::Tag::Array,
                         ErrorCode{110}) ||
        !isCallable(argument(0)))
      return fail(ErrorCode{111});
    Value output = function == B::ArrayMap || function == B::ArrayFilter
                       ? makeArray(arrayLength(receiver))
                       : undefined();
    const size_t length = arrayLength(receiver);
    for (size_t i = 0; i < length && error_.message[0] == '\0'; i++) {
      const Value item = arrayAt(receiver, i);
      Value callbackArgs[3] = {item, number(static_cast<double>(i)), receiver};
      Value callbackResult =
          callValue(argument(0), argument(1), callbackArgs, 3);
      if (function == B::ArrayMap)
        arrayPush(output, callbackResult);
      else if (function == B::ArrayFilter && isTruthy(callbackResult))
        arrayPush(output, item);
      else if (function == B::ArrayFind && isTruthy(callbackResult))
        return item;
      else if (function == B::ArraySome && isTruthy(callbackResult))
        return boolean(true);
      else if (function == B::ArrayEvery && !isTruthy(callbackResult))
        return boolean(false);
    }
    if (function == B::ArrayMap || function == B::ArrayFilter)
      return output;
    if (function == B::ArraySome)
      return boolean(false);
    if (function == B::ArrayEvery)
      return boolean(true);
    return undefined();
  }
  case B::ArrayReduce: {
    if (!requireReceiver(detail::Tag::Array, ErrorCode{112}) ||
        !isCallable(argument(0)))
      return fail(ErrorCode{111});
    const size_t length = arrayLength(receiver);
    if (length == 0 && argc < 2)
      return fail(ErrorCode{113});
    size_t index = 0;
    Value accumulator = argc > 1 ? args[1] : arrayAt(receiver, index++);
    for (; index < length && error_.message[0] == '\0'; index++) {
      Value callbackArgs[4] = {accumulator, arrayAt(receiver, index),
                               number(static_cast<double>(index)), receiver};
      accumulator = callValue(argument(0), undefined(), callbackArgs, 4);
    }
    return accumulator;
  }
  case B::ArrayReverse: {
    if (!requireReceiver(detail::Tag::Array,
                         ErrorCode{114}))
      return undefined();
    detail::ValuesPayload *values = valuesPayload(collection(receiver)->values);
    if (values == nullptr)
      return receiver;
    Value *items = valuesData(values);
    for (size_t i = 0; i < values->length / 2U; i++) {
      Value temporary = items[i];
      items[i] = items[values->length - 1U - i];
      items[values->length - 1U - i] = temporary;
    }
    return receiver;
  }
  case B::ArraySort: {
    if (!requireReceiver(detail::Tag::Array, ErrorCode{115}))
      return undefined();
    const Value comparator = argument(0);
    if (!isUndefined(comparator) && !isCallable(comparator))
      return fail(ErrorCode{116});
    detail::ValuesPayload *values = valuesPayload(collection(receiver)->values);
    if (values == nullptr)
      return receiver; // Never had an element.
    Value *items = valuesData(values);
    Value keys = undefined();
    if (isUndefined(comparator)) {
      keys = makeArray(values->length);
      for (size_t i = 0; i < values->length; i++)
        arrayPush(keys, toStringValue(items[i]));
    }
    for (size_t i = 1; i < values->length && error_.message[0] == '\0'; i++) {
      const Value item = items[i];
      const Value key = isUndefined(comparator) ? arrayAt(keys, i) : undefined();
      size_t at = i;
      while (at > 0) {
        int order = 0;
        if (isCallable(comparator)) {
          Value compareArgs[2] = {items[at - 1U], item};
          order = toNumber(callValue(comparator, undefined(), compareArgs, 2)) > 0
                      ? 1
                      : 0;
        } else {
          order = compare(arrayAt(keys, at - 1U), key) > 0 ? 1 : 0;
        }
        if (order == 0 || error_.message[0] != '\0')
          break;
        items[at] = items[at - 1U];
        if (!isUndefined(comparator)) {
          // Nothing else to move when a callback computes ordering.
        } else {
          arraySet(keys, at, arrayAt(keys, at - 1U));
        }
        at--;
      }
      items[at] = item;
      if (isUndefined(comparator))
        arraySet(keys, at, key);
    }
    return receiver;
  }
  case B::ArraySplice: {
    if (!requireReceiver(detail::Tag::Array,
                         ErrorCode{117}))
      return undefined();
    const size_t length = arrayLength(receiver);
    const size_t start =
        argc > 0 ? normalizedIndex(toNumber(args[0]), length, false) : 0;
    size_t removeCount = length - start;
    if (argc > 1) {
      const double raw = toNumber(args[1]);
      removeCount = !std::isfinite(raw) || raw >= static_cast<double>(SIZE_MAX)
                        ? (raw > 0 ? length - start : 0)
                        : static_cast<size_t>(raw <= 0 ? 0 : std::floor(raw));
      if (removeCount > length - start)
        removeCount = length - start;
    }
    const size_t insertCount = argc > 2 ? argc - 2U : 0;
    Value removed = makeArray(removeCount);
    for (size_t i = 0; i < removeCount; i++)
      arrayPush(removed, arrayAt(receiver, start + i));
    const size_t nextLength = length - removeCount + insertCount;
    if (!reserveCollection(receiver, nextLength))
      return undefined();
    detail::ValuesPayload *values = valuesPayload(collection(receiver)->values);
    if (values == nullptr)
      return removed; // Was and stays empty.
    Value *items = valuesData(values);
    const size_t tail = length - start - removeCount;
    if (tail > 0 && insertCount != removeCount) {
      std::memmove(items + start + insertCount, items + start + removeCount,
                   tail * sizeof(Value));
    }
    for (size_t i = 0; i < insertCount; i++)
      items[start + i] = share(args[i + 2U]);
    values->length = static_cast<uint32_t>(nextLength);
    return removed;
  }
  case B::ArrayAt: {
    if (!requireReceiver(detail::Tag::Array, ErrorCode{118}))
      return undefined();
    const size_t length = arrayLength(receiver);
    const double raw = toNumber(argument(0));
    if (!std::isfinite(raw) || raw < static_cast<double>(INT64_MIN) ||
        raw > static_cast<double>(INT64_MAX))
      return undefined();
    int64_t index = static_cast<int64_t>(std::trunc(raw));
    if (index < 0)
      index += static_cast<int64_t>(length);
    return index >= 0 && static_cast<size_t>(index) < length
               ? arrayAt(receiver, static_cast<size_t>(index))
               : undefined();
  }
  case B::ArrayEntries:
  case B::ArrayKeys:
  case B::ArrayValues: {
    size_t length = 0;
    if (!sequenceLength(receiver, &length)) {
      requireReceiver(detail::Tag::Array, ErrorCode{119});
      return undefined();
    }
    if (function == B::ArrayValues &&
        detail::tagOf(receiver) == detail::Tag::Array &&
        header(offsetOf(receiver))->reserved == detail::kIterator)
      return receiver;
    Value result = makeArray(length);
    for (size_t i = 0; i < length; i++) {
      if (function == B::ArrayEntries) {
        Value entry = makeArray(2);
        arrayPush(entry, number(static_cast<double>(i)));
        arrayPush(entry, sequenceAt(receiver, i));
        arrayPush(result, entry);
      } else {
        arrayPush(result, function == B::ArrayKeys
                              ? number(static_cast<double>(i))
                              : sequenceAt(receiver, i));
      }
    }
    return iterator(result);
  }
  case B::ArrayNext: {
    if (!requireReceiver(detail::Tag::Array, ErrorCode{119}))
      return undefined();
    const bool done = arrayLength(receiver) == 0;
    Value item = undefined();
    if (!done)
      collectionRemoveAt(receiver, 0, &item);
    const Value result = makeObject();
    objectSet(result, "value", item);
    objectSet(result, "done", boolean(done));
    return result;
  }
  case B::ArrayFindIndex: {
    if (!requireReceiver(detail::Tag::Array,
                         ErrorCode{120}) ||
        !isCallable(argument(0)))
      return fail(ErrorCode{111});
    for (size_t i = 0; i < arrayLength(receiver); i++) {
      Value callbackArgs[3] = {arrayAt(receiver, i),
                               number(static_cast<double>(i)), receiver};
      if (isTruthy(callValue(argument(0), argument(1), callbackArgs, 3)))
        return number(static_cast<double>(i));
      if (error_.message[0] != '\0')
        break;
    }
    return number(-1);
  }
  case B::ArrayLastIndexOf: {
    if (!requireReceiver(detail::Tag::Array,
                         ErrorCode{121}))
      return undefined();
    const size_t length = arrayLength(receiver);
    int64_t start = length == 0 ? -1 : static_cast<int64_t>(length - 1U);
    if (argc > 1) {
      const double raw = toNumber(args[1]);
      if (std::isnan(raw))
        start = 0;
      else if (std::isfinite(raw) &&
               raw > static_cast<double>(INT64_MIN) &&
               raw < static_cast<double>(INT64_MAX)) {
        start = static_cast<int64_t>(std::trunc(raw));
        if (start < 0)
          start += static_cast<int64_t>(length);
        if (start >= static_cast<int64_t>(length))
          start = static_cast<int64_t>(length) - 1;
      }
    }
    for (int64_t i = start; i >= 0; i--)
      if (strictEqual(arrayAt(receiver, static_cast<size_t>(i)), argument(0)))
        return number(static_cast<double>(i));
    return number(-1);
  }
  case B::ArrayFill: {
    if (!requireReceiver(detail::Tag::Array, ErrorCode{122}))
      return undefined();
    const size_t length = arrayLength(receiver);
    const size_t begin =
        argc > 1 ? normalizedIndex(toNumber(args[1]), length, false) : 0;
    const size_t end =
        argc > 2 ? normalizedIndex(toNumber(args[2]), length, true) : length;
    for (size_t i = begin; i < end; i++)
      arraySet(receiver, i, argument(0));
    return receiver;
  }
  case B::ArrayFlat:
  case B::ArrayFlatMap: {
    if (!requireReceiver(detail::Tag::Array, ErrorCode{123}))
      return undefined();
    const bool mapFirst = function == B::ArrayFlatMap;
    if (mapFirst && !isCallable(argument(0)))
      return fail(ErrorCode{124});
    const double rawDepth = argc > 0 ? toNumber(args[0]) : 1;
    int depth = mapFirst || !std::isfinite(rawDepth)
                    ? 1
                    : (rawDepth <= 0 ? 0 : (rawDepth >= 8 ? 8
                                                           : static_cast<int>(rawDepth)));
    if (depth < 0)
      depth = 0;
    if (depth > 8)
      depth = 8;
    Value source = receiver;
    if (mapFirst) {
      source = makeArray(arrayLength(receiver));
      for (size_t i = 0; i < arrayLength(receiver); i++) {
        Value callbackArgs[3] = {arrayAt(receiver, i),
                                 number(static_cast<double>(i)), receiver};
        arrayPush(source,
                  callValue(argument(0), argument(1), callbackArgs, 3));
      }
    }
    Value result = makeArray();
    struct Frame {
      Value value;
      size_t index;
      int depth;
    } stack[16];
    size_t stackSize = 1;
    stack[0] = {source, 0, depth};
    while (stackSize > 0 && error_.message[0] == '\0') {
      Frame &frame = stack[stackSize - 1U];
      if (frame.index >= arrayLength(frame.value)) {
        stackSize--;
        continue;
      }
      const Value item = arrayAt(frame.value, frame.index++);
      if (frame.depth > 0 && detail::tagOf(item) == detail::Tag::Array) {
        if (stackSize >= sizeof(stack) / sizeof(stack[0]))
          return fail(ErrorCode{125});
        stack[stackSize++] = {item, 0, frame.depth - 1};
      } else {
        arrayPush(result, item);
      }
    }
    return result;
  }
  case B::SetAdd:
    if (!requireReceiver(detail::Tag::Set, ErrorCode{126}))
      return undefined();
    collectionPush(receiver, argument(0), true);
    return receiver;
  case B::SetDelete: {
    if (!requireReceiver(detail::Tag::Set, ErrorCode{127}))
      return undefined();
    for (size_t i = 0; i < arrayLength(receiver); i++) {
      if (strictEqual(arrayAt(receiver, i), argument(0))) {
        collectionRemoveAt(receiver, i, nullptr);
        return boolean(true);
      }
    }
    return boolean(false);
  }
  case B::SetClear: {
    if (!requireReceiver(detail::Tag::Set, ErrorCode{128}))
      return undefined();
    detail::ValuesPayload *values = valuesPayload(collection(receiver)->values);
    if (values != nullptr)
      values->length = 0;
    return undefined();
  }
  case B::SetValues: {
    if (!requireReceiver(detail::Tag::Set, ErrorCode{129}))
      return undefined();
    return callBuiltin(B::ArrayValues, receiver, nullptr, 0);
  }
  case B::SetEntries: {
    if (!requireReceiver(detail::Tag::Set, ErrorCode{130}))
      return undefined();
    Value result = makeArray(arrayLength(receiver));
    for (size_t i = 0; i < arrayLength(receiver); i++) {
      Value entry = makeArray(2);
      const Value item = arrayAt(receiver, i);
      arrayPush(entry, item);
      arrayPush(entry, item);
      arrayPush(result, entry);
    }
    return iterator(result);
  }
  case B::PromiseResolve: {
    const Value value = argument(0);
    if (detail::tagOf(value) == detail::Tag::Promise)
      return value;
    Value promise = makePromise();
    adoptPromise(promise, value, false);
    return promise;
  }
  case B::PromiseReject: {
    Value promise = makePromise();
    adoptPromise(promise, argument(0), true);
    return promise;
  }
  case B::PromiseAll:
  case B::PromiseRace:
  case B::PromiseAllSettled:
  case B::PromiseAny:
    return combinePromises(
        argument(0),
        static_cast<uint16_t>(detail::kAllJob + static_cast<uint16_t>(function) -
                              static_cast<uint16_t>(B::PromiseAll)));
  case B::PromiseThen:
    return promiseThen(receiver, argument(0), argument(1));
  case B::PromiseCatch:
    return promiseThen(receiver, undefined(), argument(0));
  case B::PromiseFinally:
    return isCallable(argument(0))
               ? promiseThen(receiver, argument(0), argument(0),
                             detail::kFinallyJob)
               : fail(ErrorCode{131});
  case B::ErrorToString:
    if (!isErrorLike(receiver)) {
      requireReceiver(detail::Tag::Error, ErrorCode{92});
      return undefined();
    }
    return formatValue(receiver);
  case B::NumberIsFinite:
    return boolean(isNumber(argument(0)) &&
                   std::isfinite(toNumber(argument(0))));
  case B::NumberIsNaN:
    return boolean(isNumber(argument(0)) &&
                   std::isnan(toNumber(argument(0))));
  case B::NumberIsInteger: {
    const double value = toNumber(argument(0));
    return boolean(isNumber(argument(0)) && std::isfinite(value) &&
                   std::floor(value) == value);
  }
  case B::NumberValueOf:
    return number(toNumber(receiver));
  case B::NumberToFixed: {
    const double rawDigits = argc > 0 ? toNumber(args[0]) : 0;
    if (!std::isfinite(rawDigits) || rawDigits < 0 || rawDigits > 12)
      return fail(ErrorCode{132});
    char text[96];
    const int length = std::snprintf(text, sizeof(text), "%.*f",
                                     static_cast<int>(rawDigits),
                                     toNumber(receiver));
    return makeString(text, length > 0 ? static_cast<size_t>(length) : 0);
  }
  case B::NumberToString: {
    const double value = toNumber(receiver);
    const double rawRadix = argc > 0 ? toNumber(args[0]) : 10;
    if (!std::isfinite(rawRadix))
      return fail(ErrorCode{133});
    if (rawRadix < 2 || rawRadix > 36)
      return fail(ErrorCode{133});
    const int radix = static_cast<int>(rawRadix);
    if (radix == 10 || !std::isfinite(value) || std::floor(value) != value)
      return toStringValue(receiver);
    if (radix < 2 || radix > 36 || std::fabs(value) > 9007199254740991.0)
      return fail(ErrorCode{133});
    static constexpr char digits[] = "0123456789abcdefghijklmnopqrstuvwxyz";
    char reverse[72];
    size_t length = 0;
    double remaining = std::fabs(value);
    do {
      const double quotient = std::floor(remaining / radix);
      const int digit = static_cast<int>(remaining - quotient * radix);
      reverse[length++] = digits[digit];
      remaining = quotient;
    } while (remaining > 0 && length < sizeof(reverse) - 1U);
    char output[73];
    size_t at = 0;
    if (value < 0)
      output[at++] = '-';
    while (length > 0)
      output[at++] = reverse[--length];
    return makeString(output, at);
  }
  case B::StringRaw: {
    const Value raw = getProperty(argument(0), "raw", 3);
    Value result = makeString("");
    for (size_t i = 0; i < arrayLength(raw); i++) {
      if (i > 0 && i < argc)
        result = concatenate(result, args[i]);
      result = concatenate(result, arrayAt(raw, i));
    }
    return result;
  }
  case B::StringFromCharCode: {
    char *output = nullptr;
    Value result = makeStringBuffer(argc * 3U, &output);
    size_t written = 0;
    for (size_t i = 0; output != nullptr && i < argc; i++) {
      const uint32_t code = detail::toUint32(toNumber(args[i])) & 0xffffU;
      if (code <= 0x7fU) {
        output[written++] = static_cast<char>(code);
      } else if (code <= 0x7ffU) {
        output[written++] = static_cast<char>(0xc0U | (code >> 6U));
        output[written++] = static_cast<char>(0x80U | (code & 0x3fU));
      } else {
        output[written++] = static_cast<char>(0xe0U | (code >> 12U));
        output[written++] =
            static_cast<char>(0x80U | ((code >> 6U) & 0x3fU));
        output[written++] = static_cast<char>(0x80U | (code & 0x3fU));
      }
    }
    setTextLength(result, written);
    return result;
  }
  case B::DateGetTime:
  case B::DateInstanceToIsoString:
  case B::DateGetFullYear:
  case B::DateGetMonth:
  case B::DateGetDate:
  case B::DateGetDay:
  case B::DateGetHours:
  case B::DateGetMinutes:
  case B::DateGetSeconds:
  case B::DateGetMilliseconds: {
    if (!requireReceiver(detail::Tag::Date, ErrorCode{134}))
      return undefined();
    const uint32_t offset = static_cast<uint32_t>(detail::payloadOf(receiver));
    const double raw = static_cast<const detail::DatePayload *>(payload(offset))
                           ->milliseconds;
    if (function == B::DateGetTime)
      return number(raw);
    if (function == B::DateInstanceToIsoString)
      return isoDate(raw);
    if (!std::isfinite(raw))
      return detail::boxed(detail::Tag::NumberNaN);
    int64_t total = static_cast<int64_t>(std::floor(raw));
    int64_t days = total / INT64_C(86400000);
    int64_t dayTime = total % INT64_C(86400000);
    if (dayTime < 0) {
      dayTime += INT64_C(86400000);
      days--;
    }
    int year = 0;
    unsigned month = 0, day = 0;
    civilFromDays(days, year, month, day);
    if (function == B::DateGetFullYear)
      return number(year);
    if (function == B::DateGetMonth)
      return number(month - 1U);
    if (function == B::DateGetDate)
      return number(day);
    if (function == B::DateGetDay) {
      int weekday = static_cast<int>((days + 4) % 7);
      if (weekday < 0)
        weekday += 7;
      return number(weekday);
    }
    if (function == B::DateGetHours)
      return number(dayTime / INT64_C(3600000));
    dayTime %= INT64_C(3600000);
    if (function == B::DateGetMinutes)
      return number(dayTime / INT64_C(60000));
    dayTime %= INT64_C(60000);
    if (function == B::DateGetSeconds)
      return number(dayTime / 1000);
    return number(dayTime % 1000);
  }
  default:
    break;
  }

  if (function == B::RegExpTest || function == B::RegExpExec)
    return searchText(function, toStringValue(argument(0)), receiver,
                      undefined());
  if (function >= B::StringCharAt && function <= B::StringSearch) {
    if (!requireReceiver(detail::Tag::String, ErrorCode{135}))
      return undefined();
    if (function >= B::StringMatch || function == B::StringSplit ||
        function == B::StringReplace || function == B::StringReplaceAll)
      return searchText(function, receiver, argument(0), argument(1));
    const StringView text = stringView(receiver);
    if (function == B::StringCharAt || function == B::StringAt ||
        function == B::StringCharCodeAt) {
      const double rawIndex = toNumber(argument(0));
      if (!std::isfinite(rawIndex) ||
          rawIndex < static_cast<double>(INT64_MIN) ||
          rawIndex > static_cast<double>(INT64_MAX)) {
        return function == B::StringCharCodeAt
                   ? detail::boxed(detail::Tag::NumberNaN)
                   : (function == B::StringAt ? undefined() : makeString(""));
      }
      int64_t index = static_cast<int64_t>(std::trunc(rawIndex));
      if (function == B::StringAt && index < 0)
        index += static_cast<int64_t>(text.size);
      if (index < 0 || static_cast<size_t>(index) >= text.size) {
        return function == B::StringCharCodeAt
                   ? detail::boxed(detail::Tag::NumberNaN)
                   : (function == B::StringAt ? undefined() : makeString(""));
      }
      return function == B::StringCharCodeAt
                 ? number(static_cast<unsigned char>(text.data[index]))
                 : makeString(text.data + index, 1);
    }
    if (function >= B::StringSlice && function <= B::StringSubstr) {
      size_t begin = argc > 0 ? normalizedIndex(toNumber(args[0]), text.size, false)
                              : 0;
      size_t end = argc > 1 ? normalizedIndex(toNumber(args[1]), text.size, true)
                            : text.size;
      if (function == B::StringSubstr) { // The second argument is a length.
        const double length =
            isUndefined(argument(1)) ? INFINITY : toNumber(args[1]);
        end = length < static_cast<double>(text.size - begin)
                  ? begin + normalizedIndex(std::fmax(length, 0), text.size, true)
              : std::isnan(length) ? begin
                                   : text.size;
      } else if (function == B::StringSubstring && begin > end) {
        const size_t swap = begin;
        begin = end;
        end = swap;
      } else if (end < begin) {
        end = begin;
      }
      return makeString(text.data + begin, end - begin);
    }
    if (function == B::StringTrim || function == B::StringTrimStart ||
        function == B::StringTrimEnd) {
      size_t begin = 0, end = text.size;
      if (function != B::StringTrimEnd) {
        while (begin < end &&
               static_cast<unsigned char>(text.data[begin]) <= ' ')
          begin++;
      }
      if (function != B::StringTrimStart) {
        while (end > begin &&
               static_cast<unsigned char>(text.data[end - 1U]) <= ' ')
          end--;
      }
      return makeString(text.data + begin, end - begin);
    }
    if (function == B::StringUpper || function == B::StringLower) {
      char *out = nullptr;
      Value result = makeStringBuffer(text.size, &out);
      for (size_t i = 0; out != nullptr && i < text.size; i++) {
        char c = text.data[i];
        if (function == B::StringUpper && c >= 'a' && c <= 'z')
          c = static_cast<char>(c - 'a' + 'A');
        if (function == B::StringLower && c >= 'A' && c <= 'Z')
          c = static_cast<char>(c - 'A' + 'a');
        out[i] = c;
      }
      return result;
    }
    if (function == B::StringConcat) {
      Value result = receiver;
      for (size_t i = 0; i < argc && error_.message[0] == '\0'; i++)
        result = concatenate(result, args[i]);
      return result;
    }
    if (function == B::StringRepeat) {
      const double raw = toNumber(argument(0));
      if (!std::isfinite(raw) || raw < 0 || raw > UINT32_MAX)
        return fail(ErrorCode{136});
      const size_t count = static_cast<size_t>(std::floor(raw));
      if (text.size != 0 && count > UINT32_MAX / text.size)
        return fail(ErrorCode{137});
      char *output = nullptr;
      Value result = makeStringBuffer(text.size * count, &output);
      for (size_t i = 0; output != nullptr && i < count; i++)
        std::memcpy(output + i * text.size, text.data, text.size);
      return result;
    }
    if (function == B::StringPadStart || function == B::StringPadEnd) {
      const double raw = toNumber(argument(0));
      if (!std::isfinite(raw) || raw <= static_cast<double>(text.size))
        return receiver;
      if (raw > UINT32_MAX)
        return fail(ErrorCode{138});
      const size_t target = static_cast<size_t>(std::floor(raw));
      Value fillValue = argc > 1 ? toStringValue(args[1]) : makeString(" ");
      const StringView fill = stringView(fillValue);
      if (fill.size == 0)
        return receiver;
      char *output = nullptr;
      Value result = makeStringBuffer(target, &output);
      const size_t padding = target - text.size;
      const size_t textAt = function == B::StringPadStart ? padding : 0;
      for (size_t i = 0; output != nullptr && i < padding; i++) {
        const size_t at = function == B::StringPadStart ? i : text.size + i;
        output[at] = fill.data[i % fill.size];
      }
      if (output != nullptr)
        std::memcpy(output + textAt, text.data, text.size);
      return result;
    }
    Value needleValue = toStringValue(argument(0));
    const StringView needle = stringView(needleValue);
    if (function == B::StringStartsWith) {
      return boolean(needle.size <= text.size &&
                     std::memcmp(text.data, needle.data, needle.size) == 0);
    }
    if (function == B::StringEndsWith) {
      return boolean(needle.size <= text.size &&
                     std::memcmp(text.data + text.size - needle.size,
                                 needle.data, needle.size) == 0);
    }
    if (function == B::StringIndexOf || function == B::StringIncludes ||
        function == B::StringLastIndexOf) {
      int found = needle.size == 0 ? 0 : -1;
      for (size_t i = 0; needle.size > 0 && i + needle.size <= text.size; i++) {
        if (std::memcmp(text.data + i, needle.data, needle.size) == 0) {
          found = static_cast<int>(i);
          if (function != B::StringLastIndexOf)
            break;
        }
      }
      return function == B::StringIncludes ? boolean(found >= 0)
                                            : number(found);
    }
    if (function == B::StringLocaleCompare)
      return number(compare(receiver, needleValue));
  }
  return fail(ErrorCode{140});
}

// A regex is an object with hidden fields. The pattern is checked on first use.
inline Value Runtime::makeRegex(Value pattern, const char *flags,
                                size_t flagCount) {
  const uint32_t prototype = builtinPrototype(detail::BuiltinObject::RegExp);
  const Value regex = makeObject();
  if (prototype == 0 || isUndefined(regex))
    return undefined();
  const uint32_t object = offsetOf(regex);
  objectPayload(object)->parent = prototype;
  defineHidden(object, "source", 6, pattern);
  const uint32_t letters = internKey(flags, flagCount);
  defineHidden(object, "flags", 5, detail::boxed(detail::Tag::String, letters));
  for (size_t i = 0; i < flagCount; i++) {
    if (std::strchr("gimsuy", flags[i]) == nullptr)
      setError(detail::ErrorKind::SyntaxError, ErrorCode{28}, nullptr, 0);
    if (flags[i] == 'g')
      defineHidden(object, "global", 6, boolean(true));
    if (flags[i] == 'g' || flags[i] == 'y')
      defineHidden(object, "lastIndex", 9, number(0));
  }
  return regex;
}

// Sets up the search for a regex or, with anything else, for its text.
inline bool Runtime::prepareSearch(detail::Regex &regex, Value pattern,
                                   Value text) {
  regex.plain = !inherits(pattern, detail::BuiltinObject::RegExp);
  const StringView source = stringView(
      regex.plain ? toStringValue(pattern) : objectGet(pattern, "source"));
  const StringView flags = stringView(objectGet(pattern, "flags"));
  regex.pattern = source.data;
  regex.end = source.size;
  regex.text = stringView(text).data;
  regex.size = stringView(text).size;
  for (size_t i = 0; !regex.plain && i < flags.size; i++) {
    regex.ignoreCase |= flags.data[i] == 'i';
    regex.multiline |= flags.data[i] == 'm';
    regex.dotAll |= flags.data[i] == 's';
    regex.sticky |= flags.data[i] == 'y';
  }
  if (source.data == nullptr || regex.text == nullptr ||
      (!regex.plain && (detail::regexSkip(regex, 0, false,
                                          &regex.captureCount) != regex.end ||
                        regex.captureCount > 16U)))
    setError(detail::ErrorKind::SyntaxError, ErrorCode{28}, nullptr, 0);
  return error_.message[0] == '\0';
}

// Finds the next match, with a stack on the heap that grows when necessary.
inline bool Runtime::findMatch(detail::Regex &regex, size_t from) {
  constexpr uint32_t kWorkPerStep = 16;
  const uint32_t steps = stepsRemaining_ < UINT32_MAX / kWorkPerStep
                             ? stepsRemaining_
                             : UINT32_MAX / kWorkPerStep;
  if (from > regex.size || error_.message[0] != '\0')
    return false;
  regex.work = steps * kWorkPerStep;
  regex.captures[0] = static_cast<uint32_t>(from);
  regex.capacity = regex.used = 0;
  bool found = false;
  for (size_t words = 64; error_.message[0] == '\0'; words *= 2U) {
    char *data = nullptr;
    const Value stack = regex.plain
                            ? undefined()
                            : makeStringBuffer(words * sizeof(uint32_t), &data);
    regex.stack = reinterpret_cast<uint32_t *>(data);
    regex.capacity = data != nullptr ? words : 0;
    found = error_.message[0] == '\0' && detail::regexSearch(regex);
    if (data != nullptr)
      releaseBlock(offsetOf(stack));
    if (found || regex.used <= regex.capacity)
      break;
  }
  stepsRemaining_ -= steps - regex.work / kWorkPerStep;
  if (!found && regex.work == 0 && error_.message[0] == '\0')
    setError(ErrorCode{3}, nullptr, 0);
  return found;
}

inline Value Runtime::capture(const detail::Regex &regex, size_t index) {
  const uint32_t begin = regex.captures[2U * index];
  const uint32_t end = regex.captures[2U * index + 1U];
  return begin <= end && end <= regex.size
             ? makeString(regex.text + begin, end - begin)
             : undefined();
}

inline Value Runtime::matchDetails(const detail::Regex &regex, Value text) {
  const Value result = makeArray(regex.captureCount);
  for (size_t i = 0; i < regex.captureCount; i++)
    arrayPush(result, capture(regex, i));
  setProperty(result, "index", 5, number(regex.captures[0]));
  setProperty(result, "input", 5, text);
  return result;
}

// The methods that look for a regex or string in a text.
inline Value Runtime::searchText(detail::BuiltinFunction function, Value text,
                                 Value pattern, Value option) {
  using B = detail::BuiltinFunction;
  detail::Regex regex;
  if (function >= B::StringMatch &&
      !inherits(pattern, detail::BuiltinObject::RegExp)) {
    if (function >= B::RegExpTest)
      return fail(ErrorCode{29});
    pattern = makeRegex(isUndefined(pattern) ? makeString("")
                                             : toStringValue(pattern), "", 0);
  }
  if (!prepareSearch(regex, pattern, text))
    return undefined();
  const bool global =
      !regex.plain && isTruthy(objectGet(pattern, "global"));
  const uint32_t *match = regex.captures;
  auto next = [&regex, match]() { // Position to go on from, past an empty match
    size_t at = match[1];
    if (match[0] == match[1] && at < regex.size && !regex.plain)
      detail::decodeUtf8(regex.text, regex.size, at);
    else if (match[0] == match[1])
      at++;
    return at;
  };

  if (function >= B::RegExpTest || (function == B::StringMatch && !global)) {
    const bool resumes = global || regex.sticky;
    const double from = resumes ? toNumber(objectGet(pattern, "lastIndex")) : 0;
    const bool found =
        from <= static_cast<double>(regex.size) &&
        findMatch(regex, from > 0 ? static_cast<size_t>(from) : 0U);
    if (resumes)
      setProperty(pattern, "lastIndex", 9, number(found ? match[1] : 0U));
    if (function == B::RegExpTest)
      return boolean(found);
    return found ? matchDetails(regex, text) : null();
  }
  if (function == B::StringSearch)
    return number(findMatch(regex, 0) ? static_cast<double>(match[0]) : -1.0);

  if (global)
    setProperty(pattern, "lastIndex", 9, number(0));
  const Value result = makeArray(); // Matches, or pieces of the new text
  size_t copied = 0;
  auto slice = [&](size_t end) {
    arrayPush(result, makeString(regex.text + copied, end - copied));
  };
  if (function == B::StringSplit) {
    const uint32_t limit =
        isUndefined(option) ? UINT32_MAX : detail::toUint32(toNumber(option));
    const bool whole = isUndefined(pattern);
    if (regex.size == 0 && !whole && findMatch(regex, 0))
      return result;
    for (size_t at = 0; !whole && arrayLength(result) < limit &&
                        findMatch(regex, at) && match[0] < regex.size;) {
      at = next();
      if (match[1] == copied)
        continue; // Empty, right after the last one
      slice(match[0]);
      for (size_t i = 1; i < regex.captureCount; i++)
        arrayPush(result, capture(regex, i));
      at = copied = match[1];
    }
    slice(regex.size);
    if (arrayLength(result) > limit)
      setProperty(result, "length", 6, number(limit));
    return result;
  }
  if (function == B::StringMatch || function == B::StringMatchAll) {
    for (size_t at = 0; findMatch(regex, at); at = next())
      arrayPush(result, function == B::StringMatch ? capture(regex, 0)
                                                   : matchDetails(regex, text));
    if (function == B::StringMatchAll)
      return iterator(result);
    return arrayLength(result) == 0 ? null() : result;
  }
  const bool computed = isCallable(option);
  const Value replacement = computed ? option : toStringValue(option);
  const StringView form = stringView(replacement);
  const bool all = global || function == B::StringReplaceAll;
  for (size_t at = 0; findMatch(regex, at); at = next()) {
    slice(match[0]);
    copied = match[1];
    if (computed) {
      Value details[18];
      size_t count = 0;
      for (; count < regex.captureCount; count++)
        details[count] = capture(regex, count);
      details[count++] = number(match[0]);
      details[count++] = text;
      arrayPush(result, toStringValue(callValue(option, undefined(), details,
                                                count)));
    }
    // $$, $&, $1 and so on; $` and $' are left alone.
    for (size_t i = 0, begin = 0; !computed && i <= form.size; i++) {
      const char kind = i + 1U < form.size && form.data[i] == '$'
                            ? form.data[i + 1U]
                            : '\0';
      const size_t index =
          kind == '&' ? 0U : static_cast<size_t>(kind - '0'); // Or too high
      const bool insert = kind == '&' || (index > 0 && index < regex.captureCount);
      if (i < form.size && kind != '$' && !insert)
        continue;
      if (begin == 0 && i == form.size)
        arrayPush(result, replacement);
      else
        arrayPush(result, makeString(form.data + begin,
                                     i - begin + (kind == '$')));
      if (insert)
        arrayPush(result, capture(regex, index));
      begin = ++i + 1U;
    }
    if (!all)
      break;
  }
  if (arrayLength(result) == 0)
    return text;
  slice(regex.size);
  const Value separator = makeString("");
  return callBuiltin(B::ArrayJoin, result, &separator, 1);
}

#if !defined(POCKETINKJS_DISABLE_BUILTIN_JSON_PARSER)
class JsonReader {
public:
  JsonReader(Runtime &runtime, StringView input)
      : runtime_(runtime), text_(input.data), length_(input.size) {}

  Value parse() {
    skip();
    Value result = value(0);
    skip();
    if (position_ != length_ && runtime_.error().message[0] == '\0') {
      runtime_.fail(ErrorCode{141});
    }
    return result;
  }

private:
  Runtime &runtime_;
  const char *text_ = nullptr;
  size_t length_ = 0;
  size_t position_ = 0;

  void skip() {
    while (position_ < length_ &&
           (text_[position_] == ' ' || text_[position_] == '\t' ||
            text_[position_] == '\r' || text_[position_] == '\n')) {
      position_++;
    }
  }

  bool consume(char expected) {
    skip();
    if (position_ < length_ && text_[position_] == expected) {
      position_++;
      return true;
    }
    runtime_.fail(ErrorCode{142});
    return false;
  }

  bool literal(const char *word) {
    const size_t size = std::strlen(word);
    if (position_ + size <= length_ &&
        std::memcmp(text_ + position_, word, size) == 0) {
      position_ += size;
      return true;
    }
    runtime_.fail(ErrorCode{143});
    return false;
  }

  Value string() {
    skip();
    if (position_ >= length_ || text_[position_] != '"') {
      return runtime_.fail(ErrorCode{144});
    }
    const size_t start = ++position_;
    size_t scan = position_;
    bool escaped = false;
    while (scan < length_) {
      const char c = text_[scan++];
      if (!escaped && c == '"')
        break;
      if (!escaped && static_cast<unsigned char>(c) < 0x20U)
        return runtime_.fail(ErrorCode{145});
      if (!escaped && c == '\\')
        escaped = true;
      else
        escaped = false;
    }
    if (scan > length_ || scan == start || text_[scan - 1U] != '"') {
      return runtime_.fail(ErrorCode{146});
    }
    char *output = nullptr;
    Value result = runtime_.makeStringBuffer(scan - start - 1U, &output);
    if (output == nullptr) {
      return runtime_.undefined();
    }
    size_t written = 0;
    while (position_ + 1U < scan) {
      char c = text_[position_++];
      if (c != '\\') {
        output[written++] = c;
        continue;
      }
      if (position_ + 1U >= scan)
        return runtime_.fail(ErrorCode{147});
      c = text_[position_++];
      switch (c) {
      case '"':
      case '\\':
      case '/':
        output[written++] = c;
        break;
      case 'b':
        output[written++] = '\b';
        break;
      case 'f':
        output[written++] = '\f';
        break;
      case 'n':
        output[written++] = '\n';
        break;
      case 'r':
        output[written++] = '\r';
        break;
      case 't':
        output[written++] = '\t';
        break;
      case 'u': {
        if (!detail::decodeUnicodeEscape(text_, position_, scan - 1U, output,
                                         written))
          return runtime_.fail(ErrorCode{148});
        break;
      }
      default:
        return runtime_.fail(ErrorCode{147});
      }
    }
    position_ = scan;
    runtime_.setTextLength(result, written);
    return result;
  }

  Value value(size_t depth) {
    if (depth > 20)
      return runtime_.fail(ErrorCode{149});
    skip();
    if (position_ >= length_)
      return runtime_.fail(ErrorCode{150});
    const char c = text_[position_];
    if (c == '"')
      return string();
    if (c == '{') {
      position_++;
      Value object = runtime_.makeObject();
      skip();
      if (position_ < length_ && text_[position_] == '}') {
        position_++;
        return object;
      }
      while (runtime_.error().message[0] == '\0') {
        Value key = string();
        if (!consume(':'))
          break;
        Value item = value(depth + 1U);
        const StringView keyText = runtime_.stringView(key);
        runtime_.objectSet(object, keyText.data, keyText.size, item);
        skip();
        if (position_ < length_ && text_[position_] == '}') {
          position_++;
          break;
        }
        if (!consume(','))
          break;
      }
      return object;
    }
    if (c == '[') {
      position_++;
      Value array = runtime_.makeArray();
      skip();
      if (position_ < length_ && text_[position_] == ']') {
        position_++;
        return array;
      }
      while (runtime_.error().message[0] == '\0') {
        runtime_.arrayPush(array, value(depth + 1U));
        skip();
        if (position_ < length_ && text_[position_] == ']') {
          position_++;
          break;
        }
        if (!consume(','))
          break;
      }
      return array;
    }
    if (c == 't') {
      return literal("true") ? runtime_.boolean(true) : runtime_.undefined();
    }
    if (c == 'f') {
      return literal("false") ? runtime_.boolean(false) : runtime_.undefined();
    }
    if (c == 'n') {
      return literal("null") ? runtime_.null() : runtime_.undefined();
    }
    if (c == '-' || (c >= '0' && c <= '9')) {
      char *end = nullptr;
      const double parsed = std::strtod(text_ + position_, &end);
      if (end == text_ + position_ ||
          static_cast<size_t>(end - text_) > length_) {
        return runtime_.fail(ErrorCode{151});
      }
      position_ = static_cast<size_t>(end - text_);
      return runtime_.number(parsed);
    }
    return runtime_.fail(ErrorCode{152});
  }
};

inline Value Runtime::jsonParse(StringView json) {
  JsonReader reader(*this, json);
  return reader.parse();
}
#endif

inline size_t Runtime::jsonMeasure(Value value, uint32_t *parents,
                                   size_t depth, bool &ok) {
  if (!ok || depth >= 16) {
    ok = false;
    return 0;
  }
  const uint32_t identity = offsetOf(value);
  value = plain(value);
  const ValueType type =
      jsonOmits(value) ? ValueType::Undefined : typeOf(value);
  if (detail::tagOf(value) == detail::Tag::Date) {
    const uint32_t offset = static_cast<uint32_t>(detail::payloadOf(value));
    if (!validOffset(offset, detail::BlockKind::Date)) {
      ok = false;
      return 0;
    }
    Value iso = const_cast<Runtime *>(this)->isoDate(
        static_cast<const detail::DatePayload *>(payload(offset))->milliseconds);
    if (error_.message[0] != '\0') {
      ok = false;
      return 0;
    }
    return jsonMeasure(iso, parents, depth, ok);
  }
  if (type == ValueType::Promise)
    return 2;
  if (type == ValueType::String) {
    size_t length = 2;
    const StringView text = stringView(value);
    for (size_t i = 0; i < text.size; i++) {
      const unsigned char c = static_cast<unsigned char>(text.data[i]);
      length += c == '"' || c == '\\' || c == '\b' || c == '\f' ||
                        c == '\n' || c == '\r' || c == '\t'
                    ? 2
                    : (c < 0x20U ? 6 : 1);
    }
    return length;
  }
  if (type == ValueType::Number) {
    const double numeric = toNumber(value);
    return std::isfinite(numeric) ? format(value, nullptr, 0) : 4;
  }
  if (type == ValueType::Boolean)
    return detail::payloadOf(value) != 0 ? 4 : 5;
  if (type == ValueType::Null || type == ValueType::Undefined ||
      type == ValueType::Function)
    return 4;
  if (type == ValueType::Array || type == ValueType::Set) {
    for (size_t i = 0; i < depth; i++) {
      if (parents[i] == identity) {
        ok = false;
        return 0;
      }
    }
    parents[depth] = identity;
    size_t length = 2;
    for (size_t i = 0; i < arrayLength(value); i++) {
      if (i > 0)
        length++;
      length += jsonMeasure(arrayAt(value, i), parents, depth + 1U, ok);
    }
    return length;
  }
  if (detail::tagOf(value) != detail::Tag::Object)
    return 2; // Maps and built-in objects have no enumerable properties.
  for (size_t i = 0; i < depth; i++) {
    if (parents[i] == identity) {
      ok = false;
      return 0;
    }
  }
  parents[depth] = identity;
  size_t length = 2;
  uint32_t cursor = 0;
  Value key;
  Value item;
  while (nextProperty(value, cursor, &key, &item)) {
    if (jsonOmits(item))
      continue;
    if (length > 2)
      length++;
    length += jsonMeasure(key, parents, depth + 1U, ok) + 1U;
    length += jsonMeasure(item, parents, depth + 1U, ok);
  }
  return length;
}

// A getter or trap may return something longer than what was measured, so
// nothing is written past the end.
inline char *Runtime::jsonWrite(Value value, char *out, const char *end,
                                uint32_t *parents, size_t depth, bool &ok) {
  auto writeText = [&out, end, &ok](const char *text, size_t length) {
    if (length > static_cast<size_t>(end - out)) {
      ok = false;
      return;
    }
    std::memcpy(out, text, length);
    out += length;
  };
  auto put = [&out, end, &ok](char c) {
    if (out < end)
      *out++ = c;
    else
      ok = false;
  };
  if (!ok || depth >= 16) {
    ok = false;
    return out;
  }
  const uint32_t identity = offsetOf(value);
  value = plain(value);
  const ValueType type =
      jsonOmits(value) ? ValueType::Undefined : typeOf(value);
  if (detail::tagOf(value) == detail::Tag::Date) {
    const uint32_t offset = static_cast<uint32_t>(detail::payloadOf(value));
    Value iso = isoDate(
        static_cast<const detail::DatePayload *>(payload(offset))->milliseconds);
    return jsonWrite(iso, out, end, parents, depth, ok);
  }
  if (type == ValueType::Promise) {
    writeText("{}", 2);
    return out;
  }
  if (type == ValueType::String) {
    put('"');
    const char hex[] = "0123456789abcdef";
    const StringView text = stringView(value);
    for (size_t i = 0; i < text.size; i++) {
      const unsigned char c = static_cast<unsigned char>(text.data[i]);
      switch (c) {
      case '"':
        writeText("\\\"", 2);
        break;
      case '\\':
        writeText("\\\\", 2);
        break;
      case '\b':
        writeText("\\b", 2);
        break;
      case '\f':
        writeText("\\f", 2);
        break;
      case '\n':
        writeText("\\n", 2);
        break;
      case '\r':
        writeText("\\r", 2);
        break;
      case '\t':
        writeText("\\t", 2);
        break;
      default:
        if (c < 0x20U) {
          put('\\');
          put('u');
          put('0');
          put('0');
          put(hex[c >> 4U]);
          put(hex[c & 15U]);
        } else {
          put(static_cast<char>(c));
        }
        break;
      }
    }
    put('"');
    return out;
  }
  if (type == ValueType::Number) {
    const double numeric = toNumber(value);
    if (!std::isfinite(numeric)) {
      writeText("null", 4);
    } else {
      char numberText[40];
      const size_t length = format(value, numberText, sizeof(numberText));
      writeText(numberText, length);
    }
    return out;
  }
  if (type == ValueType::Boolean) {
    if (detail::payloadOf(value) != 0)
      writeText("true", 4);
    else
      writeText("false", 5);
    return out;
  }
  if (type == ValueType::Null || type == ValueType::Undefined ||
      type == ValueType::Function) {
    writeText("null", 4);
    return out;
  }
  if (type == ValueType::Array || type == ValueType::Set) {
    parents[depth] = identity;
    put('[');
    for (size_t i = 0; i < arrayLength(value); i++) {
      if (i > 0)
        put(',');
      out = jsonWrite(arrayAt(value, i), out, end, parents, depth + 1U, ok);
    }
    put(']');
    return out;
  }
  put('{');
  if (detail::tagOf(value) == detail::Tag::Object) {
    parents[depth] = identity;
    uint32_t cursor = 0;
    Value key;
    Value item;
    bool first = true;
    while (nextProperty(value, cursor, &key, &item)) {
      if (jsonOmits(item))
        continue;
      if (!first)
        put(',');
      first = false;
      out = jsonWrite(key, out, end, parents, depth + 1U, ok);
      put(':');
      out = jsonWrite(item, out, end, parents, depth + 1U, ok);
    }
  }
  put('}');
  return out;
}

inline Value Runtime::jsonStringify(Value value) {
  uint32_t parents[16] = {};
  bool ok = true;
  const size_t length = jsonMeasure(value, parents, 0, ok);
  if (!ok)
    return fail(ErrorCode{153});
  char *output = nullptr;
  Value result = makeStringBuffer(length, &output);
  if (output == nullptr)
    return undefined();
  std::memset(parents, 0, sizeof(parents));
  char *end = jsonWrite(value, output, output + length, parents, 0, ok);
  if (!ok || static_cast<size_t>(end - output) != length)
    return fail(ErrorCode{154});
  return result;
}

inline int64_t Runtime::nowMilliseconds() const {
  return options_.nowMilliseconds != nullptr
             ? options_.nowMilliseconds(options_.nowUserData)
             : 0;
}

inline int64_t Runtime::daysFromCivil(int year, unsigned month, unsigned day) {
  year -= month <= 2U;
  const int era = (year >= 0 ? year : year - 399) / 400;
  const unsigned yearOfEra = static_cast<unsigned>(year - era * 400);
  const unsigned monthPrime =
      static_cast<unsigned>(static_cast<int>(month) + (month > 2U ? -3 : 9));
  const unsigned dayOfYear =
      (153U * monthPrime + 2U) / 5U + day - 1U;
  const unsigned dayOfEra = yearOfEra * 365U + yearOfEra / 4U -
                            yearOfEra / 100U + dayOfYear;
  return static_cast<int64_t>(era) * 146097 +
         static_cast<int64_t>(dayOfEra) - 719468;
}

inline void Runtime::civilFromDays(int64_t days, int &year, unsigned &month,
                                   unsigned &day) {
  days += 719468;
  const int64_t era = (days >= 0 ? days : days - 146096) / 146097;
  const unsigned dayOfEra = static_cast<unsigned>(days - era * 146097);
  const unsigned yearOfEra =
      (dayOfEra - dayOfEra / 1460U + dayOfEra / 36524U -
       dayOfEra / 146096U) /
      365U;
  year = static_cast<int>(yearOfEra) + static_cast<int>(era) * 400;
  const unsigned dayOfYear =
      dayOfEra - (365U * yearOfEra + yearOfEra / 4U - yearOfEra / 100U);
  const unsigned monthPrime = (5U * dayOfYear + 2U) / 153U;
  day = dayOfYear - (153U * monthPrime + 2U) / 5U + 1U;
  month = static_cast<unsigned>(static_cast<int>(monthPrime) +
                                (monthPrime < 10U ? 3 : -9));
  year += month <= 2U;
}

inline Value Runtime::isoDate(double milliseconds) {
  if (!std::isfinite(milliseconds) ||
      std::fabs(milliseconds) > 8640000000000000.0)
    return fail(ErrorCode{155});
  int64_t total = static_cast<int64_t>(milliseconds);
  int64_t days = total / INT64_C(86400000);
  int64_t dayMilliseconds = total % INT64_C(86400000);
  if (dayMilliseconds < 0) {
    dayMilliseconds += INT64_C(86400000);
    days--;
  }
  int year = 0;
  unsigned month = 0, day = 0;
  civilFromDays(days, year, month, day);
  const int hour = static_cast<int>(dayMilliseconds / 3600000);
  const int minute = static_cast<int>((dayMilliseconds / 60000) % 60);
  const int second = static_cast<int>((dayMilliseconds / 1000) % 60);
  const int ms = static_cast<int>(dayMilliseconds % 1000);
  char text[40];
  const int length = year >= 0 && year <= 9999
                         ? std::snprintf(
                               text, sizeof(text),
                               "%04d-%02u-%02uT%02d:%02d:%02d.%03dZ", year,
                               month, day, hour, minute, second, ms)
                         : std::snprintf(
                               text, sizeof(text),
                               "%+07d-%02u-%02uT%02d:%02d:%02d.%03dZ", year,
                               month, day, hour, minute, second, ms);
  if (length <= 0 || static_cast<size_t>(length) >= sizeof(text))
    return fail(ErrorCode{156});
  return makeString(text, static_cast<size_t>(length));
}

} // namespace PocketInkJS

#endif
