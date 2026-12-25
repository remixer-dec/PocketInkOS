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
  uint32_t maxNativeStackBytes = 0;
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
  Uint8Array = 18,
  Map = 19,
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
  Uint8Array,
  Map,
  Module,
  ExternalScratch,
};

// Heap links and boxed object payloads are 32-bit offsets from heap_, not native
// pointers. This halves links on 64-bit tests and keeps PSRAM structures dense
// and relocatable on ESP32.

struct BlockHeader {
  uint32_t size = 0;
  BlockKind kind = BlockKind::Free;
  uint8_t marked = 0;
  // Source: imported module. String: stored somewhere, so appends must copy.
  uint16_t reserved = 0;
};

struct ObjectPayload {
  uint32_t firstProperty = 0;
  uint32_t reserved = 0;
};

struct PropertyPayload {
  uint32_t next = 0;
  uint32_t reserved = 0;
  Value key = {};
  Value value = {};
};

struct CollectionPayload {
  uint32_t values = 0;
  uint32_t reserved = 0;
};

struct ValuesPayload {
  uint32_t length = 0;
  uint32_t capacity = 0;
};

struct Uint8ArrayPayload {
  uint32_t length = 0;
  uint32_t reserved = 0;
};

struct ParameterSpan {
  uint32_t start = 0;
  uint16_t length = 0;
  uint16_t reserved = 0;
};

struct FunctionPayload {
  uint32_t source = 0;
  uint32_t bodyStart = 0;
  uint32_t bodyEnd = 0;
  uint16_t parameterCount = 0;
  uint8_t expressionBody = 0;
  uint8_t asyncBody = 0;
  ParameterSpan name = {};
};

struct PromisePayload {
  Value result = {};
  Value onFulfilled = {};
  Value onRejected = {};
  Value child = {};
  uint32_t nextJob = 0;
  uint8_t state = 0; // 0 pending, 1 fulfilled, 2 rejected, 3 adopted.
  uint8_t queued = 0;
  uint16_t reserved = 0; // 1 finally reaction, 2 process.nextTick job.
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

// Where the closing brace of an already parsed block is.
struct SkipSpan {
  uint32_t source = 0;
  uint32_t begin = 0;
  uint32_t end = 0;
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
  Uint8Array,
  Map,
  Process,
};

enum class BuiltinFunction : uint16_t {
  Require,
  SetConstructor,
  ParseInt,
  ParseFloat,
  IsNaN,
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
  SetAdd,
  SetHas,
  SetDelete,
  SetClear,
  SetValues,
  SetForEach,
  SetEntries,
  StringCharAt,
  StringSlice,
  StringSubstring,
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
  StringCharCodeAt,
  NumberIsFinite,
  NumberIsNaN,
  NumberIsInteger,
  NumberToString,
  NumberToFixed,
  NumberValueOf,
  StringFromCharCode,
  PromiseResolve,
  PromiseReject,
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
  Uint8ArrayFrom,
  Uint8ArrayOf,
  Uint8ArraySet,
  Uint8ArraySlice,
  Uint8ArrayFill,
  MapGet,
  MapSet,
  MapHas,
  MapDelete,
  MapClear,
  MapKeys,
  MapValues,
  MapEntries,
  MapForEach,
  ProcessCwd,
  ProcessNextTick,
};

static_assert(static_cast<uint16_t>(BuiltinFunction::ProcessNextTick) <
              256U);

template <size_t Width> struct BuiltinProperty {
  char name[Width] = {};
  uint8_t function = 0;
};

template <size_t Width, size_t NameSize>
constexpr BuiltinProperty<Width> builtinProperty(
    const char (&name)[NameSize], BuiltinFunction function) {
  static_assert(NameSize <= Width);
  BuiltinProperty<Width> entry;
  for (size_t i = 0; i < NameSize; i++)
    entry.name[i] = name[i];
  entry.function = static_cast<uint8_t>(function);
  return entry;
}

template <size_t Width, size_t Count>
inline Value findBuiltinProperty(const BuiltinProperty<Width> (&entries)[Count],
                                 const char *key, size_t keyLength) {
  if (keyLength >= Width)
    return boxed(Tag::Undefined);
  for (const BuiltinProperty<Width> &entry : entries) {
    if (entry.name[keyLength] == '\0' &&
        std::memcmp(entry.name, key, keyLength) == 0) {
      return boxed(Tag::BuiltinFunction, entry.function);
    }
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

  struct PropertyCacheEntry {
    uint32_t object = 0;
    uint32_t identity = 0;
    uint32_t property = 0;
  };

  static constexpr size_t kLookupCacheEntries = 4;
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
  uint8_t *heap_ = nullptr;
  uint32_t heapCapacity_ = 0;
  uint32_t heapUsed_ = 0;
  uint32_t peakHeapUsed_ = 0;
  uint32_t allocationDebt_ = 0;
  // Next-fit search positions for small and large blocks. Kept apart so a large
  // request does not step over the holes that small ones can still use.
  uint32_t allocationCursor_[2] = {8, 8};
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
  uint32_t nextObjectIdentity_ = 1;
  Value lastResult_ = {};
  uint32_t processEnv_ = 0;
  uint32_t processArgv_ = 0;
  const Value *callArguments_ = nullptr;
  size_t callArgumentCount_ = 0;
  // A pending throw reuses error_ as the parser's existing unwind signal.
  Value exception_ = {};
  Error error_ = {};
  detail::ErrorKind failureKind_ = detail::ErrorKind::Error;
  bool exceptionPending_ = false;
  bool ready_ = false;
  bool running_ = false;
  bool hasFreeBlocks_ = false;
  bool hasAdoptedPromises_ = false;
  mutable BindingCacheEntry bindingCache_[kLookupCacheEntries] = {};
  mutable PropertyCacheEntry propertyCache_[kLookupCacheEntries] = {};

  void initializeWorkspace();
  static uintptr_t stackAddress() {
    return reinterpret_cast<uintptr_t>(__builtin_frame_address(0));
  }
  void beginExecution() {
    running_ = true;
    stackBase_ = stackAddress();
  }
  bool nativeStackExhausted() const {
    // Stacks grow downward on every supported target.
    return options_.maxNativeStackBytes != 0 &&
           stackBase_ - stackAddress() > options_.maxNativeStackBytes;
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
  void collectGarbageIfNeeded() {
    // A nearly full heap lowers the threshold, so garbage never takes more than
    // a quarter of the free tail away from the next callback.
    const uint32_t headroom = (heapCapacity_ - heapUsed_) / 4U;
    if (allocationDebt_ > (options_.maxGarbageBytes < headroom
                               ? options_.maxGarbageBytes
                               : headroom))
      collectGarbage();
  }
  void clearSourceCaches() {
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
  void renewObjectIdentity(detail::ObjectPayload *object);
  detail::Uint8ArrayPayload *uint8ArrayPayload(Value value);
  const detail::Uint8ArrayPayload *uint8ArrayPayload(Value value) const;
  uint8_t *uint8ArrayData(detail::Uint8ArrayPayload *value) const {
    return reinterpret_cast<uint8_t *>(value + 1);
  }
  const uint8_t *
  uint8ArrayData(const detail::Uint8ArrayPayload *value) const {
    return reinterpret_cast<const uint8_t *>(value + 1);
  }
  size_t uint8ArrayLength(Value value) const;
  Value uint8ArrayAt(Value value, size_t index) const;
  bool uint8ArraySet(Value value, size_t index, Value item);

  int findBinding(NameRef name) const;
  bool defineBinding(NameRef name, Value value, bool constant);
  bool defineVariable(NameRef name, const Value *value);
  bool assignBinding(size_t index, Value value);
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

  // On a miss, lastProperty receives the end of the list for appendProperty.
  int findProperty(Value object, const char *key, size_t keyLength,
                   uint32_t *lastProperty = nullptr) const;
  bool appendProperty(Value object, uint32_t lastProperty, Value key,
                      Value value);
  detail::PropertyPayload *propertyPayload(uint32_t offset) {
    return static_cast<detail::PropertyPayload *>(payload(offset));
  }
  const detail::PropertyPayload *propertyPayload(uint32_t offset) const {
    return static_cast<const detail::PropertyPayload *>(payload(offset));
  }
  Value getProperty(Value receiver, const char *key, size_t keyLength);
  bool setProperty(Value receiver, const char *key, size_t keyLength,
                   Value value);
  bool deleteProperty(Value object, const char *key, size_t keyLength);
  bool deleteIndex(Value receiver, NameRef name, int64_t index, bool numeric);
  bool hasIndex(Value receiver, Value key);
  bool copyObjectProperties(Value target, Value source);
  bool getIndex(Value receiver, Value key, Value *result, NameRef *name,
                int64_t *index, bool *numeric);
  bool setIndex(Value receiver, NameRef name, int64_t index, bool numeric,
                Value value);
  bool mapSet(Value map, Value key, Value value);
  Value processEnvironment();
  Value processArguments();
  Value processCwd();

  Value makeFunction(uint32_t source, uint32_t bodyStart, uint32_t bodyEnd,
                     const detail::ParameterSpan *parameters,
                     size_t parameterCount, bool expressionBody,
                     bool asyncBody = false,
                     detail::ParameterSpan name = {});
  Value makeDate(double milliseconds);
  detail::PromisePayload *promisePayload(Value promise);
  const detail::PromisePayload *promisePayload(Value promise) const;
  Value awaitValue(Value value);
  void refreshAdoptedPromises();
  size_t runJobs(size_t maximum);
  bool queuePromiseReaction(Value promise);
  bool adoptPromise(Value promise, Value result, bool rejected);
  Value promiseThen(Value promise, Value onFulfilled, Value onRejected);
  Value callValue(Value function, Value receiver, const Value *args,
                  size_t argc);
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
  Value share(Value value) {
    if (detail::tagOf(value) == detail::Tag::String)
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
    return isUndefined(value) || typeOf(value) == ValueType::Function;
  }
  size_t jsonMeasure(Value value, uint32_t *parents, size_t depth, bool &ok);
  char *jsonWrite(Value value, char *out, uint32_t *parents, size_t depth,
                  bool &ok);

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
  if (bindings_ == nullptr || natives_ == nullptr ||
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
  exception_ = undefined();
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
  if (const detail::ErrorPayload *data = errorPayload(exception)) {
    const StringView name = stringView(data->name);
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
  uint32_t offset = hasFreeBlocks_ ? findFreeBlock(cursor, wanted) : 0;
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
    }
    block->kind = kind;
    block->marked = 0;
    block->reserved = 0;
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
  case detail::Tag::Uint8Array:
  case detail::Tag::Map:
    return ValueType::Object;
  case detail::Tag::Promise:
    return ValueType::Promise;
  case detail::Tag::BuiltinObject: {
    const detail::BuiltinObject object =
        static_cast<detail::BuiltinObject>(detail::payloadOf(value));
    return object == detail::BuiltinObject::Math ||
                   object == detail::BuiltinObject::Json ||
                   object == detail::BuiltinObject::Process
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
          static_cast<detail::BuiltinObject>(detail::payloadOf(value)) !=
              detail::BuiltinObject::Math &&
          static_cast<detail::BuiltinObject>(detail::payloadOf(value)) !=
              detail::BuiltinObject::Json &&
          static_cast<detail::BuiltinObject>(detail::payloadOf(value)) !=
              detail::BuiltinObject::Process);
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
    } else if (detail::tagOf(value) == detail::Tag::Uint8Array) {
      const size_t length = uint8ArrayLength(value);
      for (size_t i = 0; i < length; i++) {
        if (i != 0)
          append(",", 1);
        const int count = std::snprintf(
            numberText, sizeof(numberText), "%u",
            static_cast<unsigned>(uint8ArrayData(uint8ArrayPayload(value))[i]));
        if (count > 0)
          append(numberText, static_cast<size_t>(count));
      }
    } else if (detail::tagOf(value) == detail::Tag::Map) {
      append("[object Map]", 12);
    } else if (detail::tagOf(value) == detail::Tag::Error) {
      const detail::ErrorPayload *data = errorPayload(value);
      const StringView name =
          data != nullptr ? stringView(data->name) : StringView{};
      const StringView message =
          data != nullptr ? stringView(data->message) : StringView{};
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
  const size_t length = format(value, nullptr, 0);
  char *buffer = nullptr;
  Value result = makeStringBuffer(length, &buffer);
  if (buffer != nullptr) {
    format(value, buffer, length + 1U);
  }
  return result;
}

inline void Runtime::renewObjectIdentity(detail::ObjectPayload *object) {
  if (object == nullptr)
    return;
  object->reserved = nextObjectIdentity_++;
  if (nextObjectIdentity_ == 0)
    nextObjectIdentity_ = 1;
}

inline Value Runtime::makeObject() {
  const uint32_t offset = allocateBlock(detail::BlockKind::Object,
                                        sizeof(detail::ObjectPayload));
  if (offset == 0)
    return undefined();
  renewObjectIdentity(
      static_cast<detail::ObjectPayload *>(payload(offset)));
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
  if (length > UINT32_MAX ||
      length > UINT32_MAX - sizeof(detail::Uint8ArrayPayload)) {
    return fail(ErrorCode{89});
  }
  const uint32_t offset = allocateBlock(
      detail::BlockKind::Uint8Array,
      sizeof(detail::Uint8ArrayPayload) + length);
  if (offset == 0)
    return undefined();
  auto *data = static_cast<detail::Uint8ArrayPayload *>(payload(offset));
  data->length = static_cast<uint32_t>(length);
  return detail::boxed(detail::Tag::Uint8Array, offset);
}

inline Value Runtime::makeMap() {
  const uint32_t offset = allocateBlock(detail::BlockKind::Map,
                                        sizeof(detail::ObjectPayload));
  if (offset == 0)
    return undefined();
  renewObjectIdentity(
      static_cast<detail::ObjectPayload *>(payload(offset)));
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
  promise->reserved = 0;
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

inline detail::Uint8ArrayPayload *Runtime::uint8ArrayPayload(Value value) {
  const uint32_t offset = static_cast<uint32_t>(detail::payloadOf(value));
  return detail::tagOf(value) == detail::Tag::Uint8Array &&
                 validOffset(offset, detail::BlockKind::Uint8Array)
             ? static_cast<detail::Uint8ArrayPayload *>(payload(offset))
             : nullptr;
}

inline const detail::Uint8ArrayPayload *
Runtime::uint8ArrayPayload(Value value) const {
  return const_cast<Runtime *>(this)->uint8ArrayPayload(value);
}

inline size_t Runtime::uint8ArrayLength(Value value) const {
  const detail::Uint8ArrayPayload *data = uint8ArrayPayload(value);
  return data != nullptr ? data->length : 0;
}

inline Value Runtime::uint8ArrayAt(Value value, size_t index) const {
  const detail::Uint8ArrayPayload *data = uint8ArrayPayload(value);
  return data != nullptr && index < data->length
             ? number(static_cast<double>(uint8ArrayData(data)[index]))
             : undefined();
}

inline bool Runtime::uint8ArraySet(Value value, size_t index, Value item) {
  detail::Uint8ArrayPayload *data = uint8ArrayPayload(value);
  if (data == nullptr || index >= data->length)
    return false;
  uint8ArrayData(data)[index] =
      static_cast<uint8_t>(detail::toUint32(toNumber(item)) & 0xffU);
  return true;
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

inline int Runtime::findProperty(Value object, const char *key,
                                 size_t keyLength,
                                 uint32_t *lastProperty) const {
  const detail::Tag tag = detail::tagOf(object);
  if ((tag != detail::Tag::Object && tag != detail::Tag::Map) ||
      key == nullptr) {
    return 0;
  }
  const detail::BlockKind kind = tag == detail::Tag::Map
                                     ? detail::BlockKind::Map
                                     : detail::BlockKind::Object;
  const uint32_t objectOffset =
      static_cast<uint32_t>(detail::payloadOf(object));
  if (!validOffset(objectOffset, kind)) {
    return 0;
  }
  const detail::ObjectPayload *objectData =
      static_cast<const detail::ObjectPayload *>(payload(objectOffset));
  const uint32_t keyEnds =
      keyLength > 0
          ? (static_cast<uint32_t>(static_cast<uint8_t>(key[0])) << 8U) |
                static_cast<uint8_t>(key[keyLength - 1U])
          : 0;
  PropertyCacheEntry &cached = propertyCache_[
      ((objectOffset >> 3U) ^ static_cast<uint32_t>(keyLength) ^ keyEnds) &
      (kLookupCacheEntries - 1U)];
  if (cached.object == objectOffset &&
      cached.identity == objectData->reserved &&
      validOffset(cached.property, detail::BlockKind::Property)) {
    const StringView cachedKey =
        stringView(propertyPayload(cached.property)->key);
    if (cachedKey.size == keyLength && cachedKey.data != nullptr &&
        std::memcmp(cachedKey.data, key, keyLength) == 0) {
      return static_cast<int>(cached.property);
    }
  }
  uint32_t last = 0;
  uint32_t current = objectData->firstProperty;
  while (current != 0 && validOffset(current, detail::BlockKind::Property)) {
    const detail::PropertyPayload *property = propertyPayload(current);
    const StringView propertyKey = stringView(property->key);
    if (propertyKey.size == keyLength && propertyKey.data != nullptr &&
        std::memcmp(propertyKey.data, key, keyLength) == 0) {
      cached = PropertyCacheEntry{objectOffset, objectData->reserved, current};
      return static_cast<int>(current);
    }
    last = current;
    current = property->next;
  }
  if (lastProperty != nullptr)
    *lastProperty = last;
  return 0;
}

inline bool Runtime::appendProperty(Value object, uint32_t lastProperty,
                                    Value key, Value value) {
  const uint32_t offset = allocateBlock(detail::BlockKind::Property,
                                        sizeof(detail::PropertyPayload));
  if (offset == 0)
    return false;
  detail::PropertyPayload *property = propertyPayload(offset);
  property->key = share(key);
  property->value = share(value);
  if (lastProperty != 0) {
    propertyPayload(lastProperty)->next = offset;
  } else {
    static_cast<detail::ObjectPayload *>(
        payload(static_cast<uint32_t>(detail::payloadOf(object))))
        ->firstProperty = offset;
  }
  return true;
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
  const int existing = findProperty(object, key, keyLength, &lastProperty);
  if (existing != 0) {
    propertyPayload(static_cast<uint32_t>(existing))->value = share(value);
    return true;
  }
  Value keyValue = makeString(key, keyLength);
  if (isUndefined(keyValue) && error_.message[0] != '\0') {
    return false;
  }
  return appendProperty(object, lastProperty, keyValue, value);
}

inline bool Runtime::mapSet(Value map, Value key, Value value) {
  if (detail::tagOf(map) != detail::Tag::Map) {
    setError(ErrorCode{107}, nullptr, 0);
    return false;
  }
  Value keyValue = toStringValue(key);
  const StringView text = stringView(keyValue);
  if (error_.message[0] != '\0')
    return false;
  uint32_t lastProperty = 0;
  const int existing =
      findProperty(map, text.data, text.size, &lastProperty);
  if (existing != 0) {
    propertyPayload(static_cast<uint32_t>(existing))->value = share(value);
    return true;
  }
  return appendProperty(map, lastProperty, keyValue, value);
}

inline bool Runtime::deleteProperty(Value object, const char *key,
                                    size_t keyLength) {
  const detail::Tag tag = detail::tagOf(object);
  if ((tag != detail::Tag::Object && tag != detail::Tag::Map) ||
      key == nullptr)
    return false;
  const uint32_t objectOffset =
      static_cast<uint32_t>(detail::payloadOf(object));
  const detail::BlockKind kind = tag == detail::Tag::Map
                                     ? detail::BlockKind::Map
                                     : detail::BlockKind::Object;
  if (!validOffset(objectOffset, kind))
    return false;
  auto *objectData =
      static_cast<detail::ObjectPayload *>(payload(objectOffset));
  uint32_t *link = &objectData->firstProperty;
  while (*link != 0 && validOffset(*link, detail::BlockKind::Property)) {
    const uint32_t current = *link;
    detail::PropertyPayload *property = propertyPayload(current);
    const StringView propertyKey = stringView(property->key);
    if (propertyKey.size == keyLength && propertyKey.data != nullptr &&
        std::memcmp(propertyKey.data, key, keyLength) == 0) {
      *link = property->next;
      // The block and its link stay intact for a cursor standing on it; an
      // undefined key marks it as deleted and the collector reclaims it.
      property->key = undefined();
      property->value = undefined();
      renewObjectIdentity(objectData);
      return true;
    }
    link = &property->next;
  }
  return true;
}

inline bool Runtime::copyObjectProperties(Value target, Value source) {
  if (detail::tagOf(target) != detail::Tag::Object &&
      detail::tagOf(target) != detail::Tag::Map)
    return false;
  const detail::Tag tag = detail::tagOf(source);
  if (tag == detail::Tag::Object || tag == detail::Tag::Map) {
    uint32_t cursor = 0;
    Value key;
    Value item;
    while (nextProperty(source, cursor, &key, &item)) {
      const StringView text = stringView(key);
      if (!objectSet(target, text.data, text.size, item))
        return false;
    }
    return true;
  }
  if (tag == detail::Tag::Array || tag == detail::Tag::String) {
    const size_t length = tag == detail::Tag::Array
                              ? arrayLength(source)
                              : stringView(source).size;
    for (size_t i = 0; i < length; i++) {
      char key[24];
      const int count = std::snprintf(key, sizeof(key), "%lu",
                                      static_cast<unsigned long>(i));
      Value item = tag == detail::Tag::Array
                       ? arrayAt(source, i)
                       : makeString(stringView(source).data + i, 1);
      if (count < 0 || !objectSet(target, key, static_cast<size_t>(count), item))
        return false;
    }
  }
  return error_.message[0] == '\0';
}

inline Value Runtime::objectGet(Value object, const char *key,
                                size_t keyLength) const {
  if (detail::tagOf(object) == detail::Tag::Error) {
    const detail::ErrorPayload *data = errorPayload(object);
    if (data != nullptr && key != nullptr) {
      if (keyLength == 4 && std::memcmp(key, "name", 4) == 0)
        return data->name;
      if (keyLength == 7 && std::memcmp(key, "message", 7) == 0)
        return data->message;
    }
    return undefined();
  }
  const int found = findProperty(object, key, keyLength);
  return found != 0
             ? propertyPayload(static_cast<uint32_t>(found))->value
             : undefined();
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
    count++;
    property = propertyPayload(property)->next;
  }
  return count;
}

inline bool Runtime::nextProperty(Value object, uint32_t &cursor, Value *key,
                                  Value *value) const {
  uint32_t property = 0;
  if (cursor != 0) {
    if (!validOffset(cursor, detail::BlockKind::Property))
      return false;
    property = propertyPayload(cursor)->next;
  } else {
    const detail::Tag tag = detail::tagOf(object);
    const uint32_t offset = static_cast<uint32_t>(detail::payloadOf(object));
    if ((tag != detail::Tag::Object ||
         !validOffset(offset, detail::BlockKind::Object)) &&
        (tag != detail::Tag::Map ||
         !validOffset(offset, detail::BlockKind::Map)))
      return false;
    property = static_cast<const detail::ObjectPayload *>(payload(offset))
                   ->firstProperty;
  }
  for (; property != 0 && validOffset(property, detail::BlockKind::Property);
       property = propertyPayload(property)->next) {
    const detail::PropertyPayload *item = propertyPayload(property);
    if (isUndefined(item->key))
      continue; // Deleted while the cursor stood in front of it.
    cursor = property;
    *key = item->key;
    *value = item->value;
    return true;
  }
  return false;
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
    const bool local = frameBase_ != 0 && cached.index >= frameBase_;
    if (matches(binding) &&
        (local || !isModuleSource(binding.nameOwner) ||
         binding.nameOwner == requester)) {
      return cached.index;
    }
  }
  if (frameBase_ != 0) {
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
      frameBase_ == 0 ? bindingCount_ : globalBindingCount_;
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

inline bool Runtime::defineBinding(NameRef name, Value value, bool constant) {
  const uint16_t visibleStart = frameBase_;
  const bool globalModuleBinding =
      frameBase_ == 0 && scopeDepth_ == 0 && isModuleSource(name.owner);
  for (size_t i = bindingCount_; i > visibleStart; i--) {
    const detail::Binding &binding = bindings_[i - 1U];
    if (globalModuleBinding && binding.nameOwner != name.owner) {
      continue;
    }
    if (binding.scopeDepth == scopeDepth_ && binding.nameLength == name.length &&
        std::memcmp(binding.name, name.data, name.length) == 0) {
      setError(ErrorCode{11}, nullptr, 0);
      return false;
    }
  }
  if (bindingCount_ >= options_.maxBindings) {
    setError(ErrorCode{12}, nullptr, 0);
    return false;
  }
  detail::Binding &binding = bindings_[bindingCount_++];
  binding.name = name.data;
  binding.nameLength = name.length;
  binding.nameOwner = name.owner;
  binding.value = share(value);
  binding.constant = constant ? 1U : 0U;
  binding.scopeDepth = static_cast<uint8_t>(scopeDepth_ > 255U ? 255U
                                                               : scopeDepth_);
  if (frameBase_ == 0 && scopeDepth_ == 0) {
    globalBindingCount_ = bindingCount_;
  }
  return true;
}

inline bool Runtime::assignBinding(size_t index, Value value) {
  if (index >= bindingCount_) {
    setError(detail::ErrorKind::ReferenceError, ErrorCode{13}, nullptr, 0);
    return false;
  }
  if (bindings_[index].constant != 0) {
    setError(detail::ErrorKind::TypeError, ErrorCode{14}, nullptr, 0);
    return false;
  }
  bindings_[index].value = share(value);
  return true;
}

// `var`: declaring a name that the current function already holds assigns to it.
// A null value declares without initializing.
inline bool Runtime::defineVariable(NameRef name, const Value *value) {
  for (size_t i = bindingCount_; i > frameBase_; i--) {
    const detail::Binding &binding = bindings_[i - 1U];
    if (binding.constant == 0 && binding.nameOwner == name.owner &&
        binding.nameLength == name.length &&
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
  if (equals("Set"))
    return detail::boxed(detail::Tag::BuiltinFunction,
                         static_cast<uint16_t>(
                             detail::BuiltinFunction::SetConstructor));
  if (equals("Uint8Array"))
    return detail::boxed(
        detail::Tag::BuiltinObject,
        static_cast<uint8_t>(detail::BuiltinObject::Uint8Array));
  if (equals("Map"))
    return detail::boxed(detail::Tag::BuiltinObject,
                         static_cast<uint8_t>(detail::BuiltinObject::Map));
  if (equals("process"))
    return detail::boxed(detail::Tag::BuiltinObject,
                         static_cast<uint8_t>(detail::BuiltinObject::Process));
  if (equals("parseInt"))
    return detail::boxed(detail::Tag::BuiltinFunction,
                         static_cast<uint16_t>(detail::BuiltinFunction::ParseInt));
  if (equals("parseFloat"))
    return detail::boxed(
        detail::Tag::BuiltinFunction,
        static_cast<uint16_t>(detail::BuiltinFunction::ParseFloat));
  if (equals("isNaN"))
    return detail::boxed(detail::Tag::BuiltinFunction,
                         static_cast<uint16_t>(detail::BuiltinFunction::IsNaN));
  if (equals("Math"))
    return detail::boxed(detail::Tag::BuiltinObject,
                         static_cast<uint8_t>(detail::BuiltinObject::Math));
  if (equals("JSON"))
    return detail::boxed(detail::Tag::BuiltinObject,
                         static_cast<uint8_t>(detail::BuiltinObject::Json));
  if (equals("Date"))
    return detail::boxed(detail::Tag::BuiltinObject,
                         static_cast<uint8_t>(detail::BuiltinObject::Date));
  if (equals("Array"))
    return detail::boxed(detail::Tag::BuiltinObject,
                         static_cast<uint8_t>(detail::BuiltinObject::Array));
  if (equals("Object"))
    return detail::boxed(detail::Tag::BuiltinObject,
                         static_cast<uint8_t>(detail::BuiltinObject::Object));
  if (equals("String"))
    return detail::boxed(detail::Tag::BuiltinObject,
                         static_cast<uint8_t>(detail::BuiltinObject::String));
  if (equals("Number"))
    return detail::boxed(detail::Tag::BuiltinObject,
                         static_cast<uint8_t>(detail::BuiltinObject::Number));
  if (equals("Boolean"))
    return detail::boxed(detail::Tag::BuiltinObject,
                         static_cast<uint8_t>(detail::BuiltinObject::Boolean));
  if (equals("Promise"))
    return detail::boxed(detail::Tag::BuiltinObject,
                         static_cast<uint8_t>(detail::BuiltinObject::Promise));
  if (equals("Error"))
    return detail::boxed(detail::Tag::BuiltinObject,
                         static_cast<uint8_t>(detail::BuiltinObject::Error));
  if (equals("TypeError"))
    return detail::boxed(
        detail::Tag::BuiltinObject,
        static_cast<uint8_t>(detail::BuiltinObject::TypeError));
  if (equals("RangeError"))
    return detail::boxed(
        detail::Tag::BuiltinObject,
        static_cast<uint8_t>(detail::BuiltinObject::RangeError));
  if (equals("ReferenceError"))
    return detail::boxed(
        detail::Tag::BuiltinObject,
        static_cast<uint8_t>(detail::BuiltinObject::ReferenceError));
  if (equals("SyntaxError"))
    return detail::boxed(
        detail::Tag::BuiltinObject,
        static_cast<uint8_t>(detail::BuiltinObject::SyntaxError));
  if (equals("EvalError"))
    return detail::boxed(
        detail::Tag::BuiltinObject,
        static_cast<uint8_t>(detail::BuiltinObject::EvalError));
  if (equals("URIError"))
    return detail::boxed(detail::Tag::BuiltinObject,
                         static_cast<uint8_t>(detail::BuiltinObject::UriError));
  return undefined();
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
  return executeModule(*module);
}

inline Value Runtime::get(const char *name) const {
  if (name == nullptr) {
    return undefined();
  }
  NameRef ref{name, static_cast<uint16_t>(std::strlen(name)), entrySource_};
  const int binding = findBinding(ref);
  return binding >= 0 ? bindings_[binding].value : builtinGlobal(ref);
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
  using B = detail::BuiltinFunction;
  switch (object) {
  case detail::BuiltinObject::Math: {
    if (is("PI"))
      return number(3.14159265358979323846);
    if (is("E"))
      return number(2.71828182845904523536);
    static constexpr detail::BuiltinProperty<7> properties[] = {
        detail::builtinProperty<7>("abs", B::MathAbs),
        detail::builtinProperty<7>("floor", B::MathFloor),
        detail::builtinProperty<7>("ceil", B::MathCeil),
        detail::builtinProperty<7>("round", B::MathRound),
        detail::builtinProperty<7>("min", B::MathMin),
        detail::builtinProperty<7>("max", B::MathMax),
        detail::builtinProperty<7>("pow", B::MathPow),
        detail::builtinProperty<7>("sqrt", B::MathSqrt),
        detail::builtinProperty<7>("trunc", B::MathTrunc),
        detail::builtinProperty<7>("sin", B::MathSin),
        detail::builtinProperty<7>("cos", B::MathCos),
        detail::builtinProperty<7>("tan", B::MathTan),
        detail::builtinProperty<7>("log", B::MathLog),
        detail::builtinProperty<7>("exp", B::MathExp),
        detail::builtinProperty<7>("atan2", B::MathAtan2),
        detail::builtinProperty<7>("random", B::MathRandom),
    };
    return detail::findBuiltinProperty(properties, key, keyLength);
  }
  case detail::BuiltinObject::Json: {
    static constexpr detail::BuiltinProperty<10> properties[] = {
        detail::builtinProperty<10>("parse", B::JsonParse),
        detail::builtinProperty<10>("stringify", B::JsonStringify),
    };
    return detail::findBuiltinProperty(properties, key, keyLength);
  }
  case detail::BuiltinObject::Date: {
    static constexpr detail::BuiltinProperty<12> properties[] = {
        detail::builtinProperty<12>("now", B::DateNow),
        detail::builtinProperty<12>("parse", B::DateParse),
        detail::builtinProperty<12>("UTC", B::DateUtc),
        detail::builtinProperty<12>("toISOString", B::DateToIsoString),
    };
    return detail::findBuiltinProperty(properties, key, keyLength);
  }
  case detail::BuiltinObject::Array: {
    static constexpr detail::BuiltinProperty<8> properties[] = {
        detail::builtinProperty<8>("isArray", B::ArrayIsArray),
        detail::builtinProperty<8>("from", B::ArrayFrom),
    };
    return detail::findBuiltinProperty(properties, key, keyLength);
  }
  case detail::BuiltinObject::Object: {
    static constexpr detail::BuiltinProperty<15> properties[] = {
        detail::builtinProperty<15>("keys", B::ObjectKeys),
        detail::builtinProperty<15>("values", B::ObjectValues),
        detail::builtinProperty<15>("entries", B::ObjectEntries),
        detail::builtinProperty<15>("assign", B::ObjectAssign),
        detail::builtinProperty<15>("hasOwn", B::ObjectHasOwn),
        detail::builtinProperty<15>("fromEntries", B::ObjectFromEntries),
        detail::builtinProperty<15>("defineProperty",
                                    B::ObjectDefineProperty),
    };
    return detail::findBuiltinProperty(properties, key, keyLength);
  }
  case detail::BuiltinObject::String: {
    static constexpr detail::BuiltinProperty<13> properties[] = {
        detail::builtinProperty<13>("fromCharCode", B::StringFromCharCode),
    };
    return detail::findBuiltinProperty(properties, key, keyLength);
  }
  case detail::BuiltinObject::Number: {
    if (is("MAX_SAFE_INTEGER"))
      return number(9007199254740991.0);
    if (is("MIN_SAFE_INTEGER"))
      return number(-9007199254740991.0);
    if (is("EPSILON"))
      return number(2.22044604925031308085e-16);
    static constexpr detail::BuiltinProperty<11> properties[] = {
        detail::builtinProperty<11>("isFinite", B::NumberIsFinite),
        detail::builtinProperty<11>("isNaN", B::NumberIsNaN),
        detail::builtinProperty<11>("isInteger", B::NumberIsInteger),
        detail::builtinProperty<11>("parseInt", B::ParseInt),
        detail::builtinProperty<11>("parseFloat", B::ParseFloat),
    };
    return detail::findBuiltinProperty(properties, key, keyLength);
  }
  case detail::BuiltinObject::Promise: {
    static constexpr detail::BuiltinProperty<8> properties[] = {
        detail::builtinProperty<8>("resolve", B::PromiseResolve),
        detail::builtinProperty<8>("reject", B::PromiseReject),
    };
    return detail::findBuiltinProperty(properties, key, keyLength);
  }
  case detail::BuiltinObject::Uint8Array: {
    static constexpr detail::BuiltinProperty<5> properties[] = {
        detail::builtinProperty<5>("from", B::Uint8ArrayFrom),
        detail::builtinProperty<5>("of", B::Uint8ArrayOf),
    };
    return detail::findBuiltinProperty(properties, key, keyLength);
  }
  case detail::BuiltinObject::Process:
    if (is("env"))
      return processEnvironment();
    if (is("argv"))
      return processArguments();
    if (is("pid"))
      return number(1);
    if (is("cwd"))
      return detail::boxed(
          detail::Tag::BuiltinFunction,
          static_cast<uint16_t>(detail::BuiltinFunction::ProcessCwd));
    if (is("nextTick"))
      return detail::boxed(
          detail::Tag::BuiltinFunction,
          static_cast<uint16_t>(detail::BuiltinFunction::ProcessNextTick));
    break;
  case detail::BuiltinObject::Map:
  case detail::BuiltinObject::Boolean:
  case detail::BuiltinObject::Error:
  case detail::BuiltinObject::TypeError:
  case detail::BuiltinObject::RangeError:
  case detail::BuiltinObject::ReferenceError:
  case detail::BuiltinObject::SyntaxError:
  case detail::BuiltinObject::EvalError:
  case detail::BuiltinObject::UriError:
    break;
  }
  return undefined();
}

inline Value Runtime::getProperty(Value receiver, const char *key,
                                  size_t keyLength) {
  auto is = [key, keyLength](const char *name) {
    const size_t length = std::strlen(name);
    return length == keyLength && std::memcmp(key, name, length) == 0;
  };
  using B = detail::BuiltinFunction;
  if (detail::tagOf(receiver) == detail::Tag::Null ||
      detail::tagOf(receiver) == detail::Tag::Undefined) {
    setError(detail::ErrorKind::TypeError,
             ErrorCode{224}, nullptr, 0);
    return undefined();
  }
  switch (detail::tagOf(receiver)) {
  case detail::Tag::Object:
    return objectGet(receiver, key, keyLength);
  case detail::Tag::Error: {
    const detail::ErrorPayload *data = errorPayload(receiver);
    if (data == nullptr)
      return undefined();
    if (is("name"))
      return data->name;
    if (is("message"))
      return data->message;
    if (is("toString"))
      return detail::boxed(
          detail::Tag::BuiltinFunction,
          static_cast<uint16_t>(detail::BuiltinFunction::ErrorToString));
    return undefined();
  }
  case detail::Tag::BuiltinObject:
    return builtinProperty(
        static_cast<detail::BuiltinObject>(detail::payloadOf(receiver)), key,
        keyLength);
  case detail::Tag::Array: {
    if (is("length"))
      return number(static_cast<double>(arrayLength(receiver)));
    static constexpr detail::BuiltinProperty<12> properties[] = {
        detail::builtinProperty<12>("push", B::ArrayPush),
        detail::builtinProperty<12>("pop", B::ArrayPop),
        detail::builtinProperty<12>("shift", B::ArrayShift),
        detail::builtinProperty<12>("unshift", B::ArrayUnshift),
        detail::builtinProperty<12>("slice", B::ArraySlice),
        detail::builtinProperty<12>("indexOf", B::ArrayIndexOf),
        detail::builtinProperty<12>("includes", B::ArrayIncludes),
        detail::builtinProperty<12>("join", B::ArrayJoin),
        detail::builtinProperty<12>("concat", B::ArrayConcat),
        detail::builtinProperty<12>("forEach", B::ArrayForEach),
        detail::builtinProperty<12>("map", B::ArrayMap),
        detail::builtinProperty<12>("filter", B::ArrayFilter),
        detail::builtinProperty<12>("reduce", B::ArrayReduce),
        detail::builtinProperty<12>("find", B::ArrayFind),
        detail::builtinProperty<12>("some", B::ArraySome),
        detail::builtinProperty<12>("every", B::ArrayEvery),
        detail::builtinProperty<12>("reverse", B::ArrayReverse),
        detail::builtinProperty<12>("sort", B::ArraySort),
        detail::builtinProperty<12>("splice", B::ArraySplice),
        detail::builtinProperty<12>("at", B::ArrayAt),
        detail::builtinProperty<12>("entries", B::ArrayEntries),
        detail::builtinProperty<12>("keys", B::ArrayKeys),
        detail::builtinProperty<12>("values", B::ArrayValues),
        detail::builtinProperty<12>("findIndex", B::ArrayFindIndex),
        detail::builtinProperty<12>("lastIndexOf", B::ArrayLastIndexOf),
        detail::builtinProperty<12>("fill", B::ArrayFill),
        detail::builtinProperty<12>("flat", B::ArrayFlat),
        detail::builtinProperty<12>("flatMap", B::ArrayFlatMap),
        detail::builtinProperty<12>("toString", B::ArrayJoin),
    };
    return detail::findBuiltinProperty(properties, key, keyLength);
  }
  case detail::Tag::Set: {
    if (is("size"))
      return number(static_cast<double>(arrayLength(receiver)));
    static constexpr detail::BuiltinProperty<8> properties[] = {
        detail::builtinProperty<8>("add", B::SetAdd),
        detail::builtinProperty<8>("has", B::SetHas),
        detail::builtinProperty<8>("delete", B::SetDelete),
        detail::builtinProperty<8>("clear", B::SetClear),
        detail::builtinProperty<8>("values", B::SetValues),
        detail::builtinProperty<8>("keys", B::SetValues),
        detail::builtinProperty<8>("entries", B::SetEntries),
        detail::builtinProperty<8>("forEach", B::SetForEach),
    };
    return detail::findBuiltinProperty(properties, key, keyLength);
  }
  case detail::Tag::Uint8Array: {
    if (is("length") || is("byteLength"))
      return number(static_cast<double>(uint8ArrayLength(receiver)));
    static constexpr detail::BuiltinProperty<9> properties[] = {
        detail::builtinProperty<9>("set", B::Uint8ArraySet),
        detail::builtinProperty<9>("slice", B::Uint8ArraySlice),
        detail::builtinProperty<9>("subarray", B::Uint8ArraySlice),
        detail::builtinProperty<9>("fill", B::Uint8ArrayFill),
    };
    return detail::findBuiltinProperty(properties, key, keyLength);
  }
  case detail::Tag::Map: {
    if (is("size"))
      return number(static_cast<double>(objectPropertyCount(receiver)));
    static constexpr detail::BuiltinProperty<8> properties[] = {
        detail::builtinProperty<8>("get", B::MapGet),
        detail::builtinProperty<8>("set", B::MapSet),
        detail::builtinProperty<8>("has", B::MapHas),
        detail::builtinProperty<8>("delete", B::MapDelete),
        detail::builtinProperty<8>("clear", B::MapClear),
        detail::builtinProperty<8>("keys", B::MapKeys),
        detail::builtinProperty<8>("values", B::MapValues),
        detail::builtinProperty<8>("entries", B::MapEntries),
        detail::builtinProperty<8>("forEach", B::MapForEach),
    };
    const Value method =
        detail::findBuiltinProperty(properties, key, keyLength);
    return isUndefined(method) ? objectGet(receiver, key, keyLength) : method;
  }
  case detail::Tag::String: {
    if (is("length"))
      return number(static_cast<double>(stringView(receiver).size));
    static constexpr detail::BuiltinProperty<12> properties[] = {
        detail::builtinProperty<12>("charAt", B::StringCharAt),
        detail::builtinProperty<12>("slice", B::StringSlice),
        detail::builtinProperty<12>("substring", B::StringSubstring),
        detail::builtinProperty<12>("includes", B::StringIncludes),
        detail::builtinProperty<12>("indexOf", B::StringIndexOf),
        detail::builtinProperty<12>("startsWith", B::StringStartsWith),
        detail::builtinProperty<12>("endsWith", B::StringEndsWith),
        detail::builtinProperty<12>("trim", B::StringTrim),
        detail::builtinProperty<12>("toUpperCase", B::StringUpper),
        detail::builtinProperty<12>("toLowerCase", B::StringLower),
        detail::builtinProperty<12>("split", B::StringSplit),
        detail::builtinProperty<12>("at", B::StringAt),
        detail::builtinProperty<12>("replace", B::StringReplace),
        detail::builtinProperty<12>("replaceAll", B::StringReplaceAll),
        detail::builtinProperty<12>("repeat", B::StringRepeat),
        detail::builtinProperty<12>("padStart", B::StringPadStart),
        detail::builtinProperty<12>("padEnd", B::StringPadEnd),
        detail::builtinProperty<12>("trimStart", B::StringTrimStart),
        detail::builtinProperty<12>("trimEnd", B::StringTrimEnd),
        detail::builtinProperty<12>("lastIndexOf", B::StringLastIndexOf),
        detail::builtinProperty<12>("concat", B::StringConcat),
        detail::builtinProperty<12>("charCodeAt", B::StringCharCodeAt),
    };
    return detail::findBuiltinProperty(properties, key, keyLength);
  }
  case detail::Tag::NumberNaN: {
    static constexpr detail::BuiltinProperty<9> properties[] = {
        detail::builtinProperty<9>("toString", B::NumberToString),
        detail::builtinProperty<9>("toFixed", B::NumberToFixed),
        detail::builtinProperty<9>("valueOf", B::NumberValueOf),
    };
    return detail::findBuiltinProperty(properties, key, keyLength);
  }
  case detail::Tag::Promise: {
    static constexpr detail::BuiltinProperty<8> properties[] = {
        detail::builtinProperty<8>("then", B::PromiseThen),
        detail::builtinProperty<8>("catch", B::PromiseCatch),
        detail::builtinProperty<8>("finally", B::PromiseFinally),
    };
    return detail::findBuiltinProperty(properties, key, keyLength);
  }
  case detail::Tag::Date: {
    static constexpr detail::BuiltinProperty<19> properties[] = {
        detail::builtinProperty<19>("getTime", B::DateGetTime),
        detail::builtinProperty<19>("valueOf", B::DateGetTime),
        detail::builtinProperty<19>("toISOString", B::DateInstanceToIsoString),
        detail::builtinProperty<19>("toJSON", B::DateInstanceToIsoString),
        detail::builtinProperty<19>("getFullYear", B::DateGetFullYear),
        detail::builtinProperty<19>("getUTCFullYear", B::DateGetFullYear),
        detail::builtinProperty<19>("getMonth", B::DateGetMonth),
        detail::builtinProperty<19>("getUTCMonth", B::DateGetMonth),
        detail::builtinProperty<19>("getDate", B::DateGetDate),
        detail::builtinProperty<19>("getUTCDate", B::DateGetDate),
        detail::builtinProperty<19>("getDay", B::DateGetDay),
        detail::builtinProperty<19>("getUTCDay", B::DateGetDay),
        detail::builtinProperty<19>("getHours", B::DateGetHours),
        detail::builtinProperty<19>("getUTCHours", B::DateGetHours),
        detail::builtinProperty<19>("getMinutes", B::DateGetMinutes),
        detail::builtinProperty<19>("getUTCMinutes", B::DateGetMinutes),
        detail::builtinProperty<19>("getSeconds", B::DateGetSeconds),
        detail::builtinProperty<19>("getUTCSeconds", B::DateGetSeconds),
        detail::builtinProperty<19>("getMilliseconds", B::DateGetMilliseconds),
        detail::builtinProperty<19>("getUTCMilliseconds",
                                    B::DateGetMilliseconds),
    };
    return detail::findBuiltinProperty(properties, key, keyLength);
  }
  default:
    break;
  }
  return undefined();
}

inline bool Runtime::setProperty(Value receiver, const char *key,
                                 size_t keyLength, Value value) {
  if (detail::tagOf(receiver) == detail::Tag::Object ||
      detail::tagOf(receiver) == detail::Tag::Map) {
    return objectSet(receiver, key, keyLength, value);
  }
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
  setError(detail::ErrorKind::TypeError, ErrorCode{20}, nullptr, 0);
  return false;
}

inline bool Runtime::getIndex(Value receiver, Value key, Value *result,
                              NameRef *name, int64_t *index, bool *numeric) {
  if (result == nullptr || name == nullptr || index == nullptr ||
      numeric == nullptr) {
    return false;
  }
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
    }
  }
  if (*numeric && (detail::tagOf(receiver) == detail::Tag::Array ||
                   detail::tagOf(receiver) == detail::Tag::Set ||
                   detail::tagOf(receiver) == detail::Tag::String ||
                   detail::tagOf(receiver) == detail::Tag::Uint8Array)) {
    if (detail::tagOf(receiver) == detail::Tag::String) {
      const StringView text = stringView(receiver);
      *result = static_cast<size_t>(*index) < text.size
                    ? makeString(text.data + *index, 1)
                    : undefined();
    } else if (detail::tagOf(receiver) == detail::Tag::Uint8Array) {
      *result = uint8ArrayAt(receiver, static_cast<size_t>(*index));
    } else {
      *result = arrayAt(receiver, static_cast<size_t>(*index));
    }
    return true;
  }
  Value keyText = toStringValue(key);
  const StringView text = stringView(keyText);
  if (text.size > UINT16_MAX) {
    setError(ErrorCode{21}, nullptr, 0);
    return false;
  }
  *name = NameRef{text.data, static_cast<uint16_t>(text.size),
                  static_cast<uint32_t>(detail::payloadOf(keyText))};
  *result = getProperty(receiver, text.data, text.size);
  return error_.message[0] == '\0';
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
  if (numeric && detail::tagOf(receiver) == detail::Tag::Uint8Array)
    return index >= 0 &&
           uint8ArraySet(receiver, static_cast<size_t>(index), value);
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
  if (numeric && detail::tagOf(receiver) == detail::Tag::Uint8Array)
    return false;
  if ((detail::tagOf(receiver) == detail::Tag::Object ||
       detail::tagOf(receiver) == detail::Tag::Map) &&
      name.data != nullptr)
    return deleteProperty(receiver, name.data, name.length);
  return false;
}

inline bool Runtime::hasIndex(Value receiver, Value key) {
  const detail::Tag tag = detail::tagOf(receiver);
  if (tag != detail::Tag::Object && tag != detail::Tag::Array &&
      tag != detail::Tag::String && tag != detail::Tag::Set &&
      tag != detail::Tag::Uint8Array && tag != detail::Tag::Map &&
      tag != detail::Tag::Promise && tag != detail::Tag::Date &&
      tag != detail::Tag::Error && tag != detail::Tag::BuiltinObject) {
    setError(detail::ErrorKind::TypeError, ErrorCode{229}, nullptr, 0);
    return false;
  }
  Value keyText = toStringValue(key);
  if (error_.message[0] != '\0')
    return false;
  const StringView text = stringView(keyText);
  if (tag == detail::Tag::Object || tag == detail::Tag::Map)
    return findProperty(receiver, text.data, text.size) != 0;
  if (tag != detail::Tag::Array && tag != detail::Tag::String &&
      tag != detail::Tag::Uint8Array)
    return !isUndefined(getProperty(receiver, text.data, text.size));
  if (text.size == 6 && std::memcmp(text.data, "length", 6) == 0)
    return true;
  if (text.size == 0)
    return false;
  uint64_t index = 0;
  for (size_t i = 0; i < text.size; i++) {
    if (text.data[i] < '0' || text.data[i] > '9')
      return !isUndefined(getProperty(receiver, text.data, text.size));
    index = index * 10U + static_cast<uint64_t>(text.data[i] - '0');
    if (index > SIZE_MAX)
      return false;
  }
  const size_t length = tag == detail::Tag::Array
                            ? arrayLength(receiver)
                        : tag == detail::Tag::Uint8Array
                            ? uint8ArrayLength(receiver)
                            : stringView(receiver).size;
  return index < length;
}

inline Value Runtime::makeFunction(
    uint32_t source, uint32_t bodyStart, uint32_t bodyEnd,
    const detail::ParameterSpan *parameters, size_t parameterCount,
    bool expressionBody, bool asyncBody, detail::ParameterSpan name) {
  if (parameterCount > UINT16_MAX || bodyEnd < bodyStart ||
      !validOffset(source, detail::BlockKind::Source)) {
    return fail(ErrorCode{24});
  }
  const uint32_t offset = allocateBlock(
      detail::BlockKind::Function,
      sizeof(detail::FunctionPayload) +
          parameterCount * sizeof(detail::ParameterSpan));
  if (offset == 0) {
    return undefined();
  }
  auto *function =
      static_cast<detail::FunctionPayload *>(payload(offset));
  function->source = source;
  function->bodyStart = bodyStart;
  function->bodyEnd = bodyEnd;
  function->parameterCount = static_cast<uint16_t>(parameterCount);
  function->expressionBody = expressionBody ? 1U : 0U;
  function->asyncBody = asyncBody ? 1U : 0U;
  function->name = name;
  if (parameterCount > 0) {
    std::memcpy(reinterpret_cast<uint8_t *>(function) + sizeof(*function),
                parameters,
                parameterCount * sizeof(detail::ParameterSpan));
  }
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
  if (data->queued != 0) {
    return true;
  }
  const uint32_t offset = static_cast<uint32_t>(detail::payloadOf(promise));
  data->nextJob = 0;
  if (promiseJobTail_ != 0) {
    detail::PromisePayload *tail = promisePayload(
        detail::boxed(detail::Tag::Promise, promiseJobTail_));
    if (tail == nullptr) {
      setError(ErrorCode{5}, nullptr, 0);
      return false;
    }
    tail->nextJob = offset;
  } else {
    promiseJobHead_ = offset;
  }
  promiseJobTail_ = offset;
  data->queued = 1;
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
                                  Value onRejected) {
  detail::PromisePayload *data = promisePayload(promise);
  if (data == nullptr) {
    return fail(ErrorCode{27});
  }
  if (!isUndefined(data->child)) {
    return fail(ErrorCode{28});
  }
  if (!isUndefined(onFulfilled) && !isCallable(onFulfilled)) {
    return fail(ErrorCode{29});
  }
  if (!isUndefined(onRejected) && !isCallable(onRejected)) {
    return fail(ErrorCode{30});
  }
  Value child = makePromise();
  if (isUndefined(child)) {
    return child;
  }
  data->onFulfilled = onFulfilled;
  data->onRejected = onRejected;
  data->child = child;
  if (data->state == 1 || data->state == 2) {
    queuePromiseReaction(promise);
  }
  return child;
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
  beginExecution();
  const size_t completed = runJobs(maximum);
  running_ = false;
  collectGarbageIfNeeded();
  return {error_.message[0] == '\0', number(static_cast<double>(completed))};
}

inline size_t Runtime::runJobs(size_t maximum) {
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
    const uint16_t jobKind = data->reserved;
    const bool finallyHandler = jobKind == 1;
    const bool nextTickJob = jobKind == 2;
    data->reserved = 0;
    data->onFulfilled = undefined();
    data->onRejected = undefined();
    data->child = undefined();
    if (nextTickJob) {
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
    if (isCallable(handler)) {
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
  case detail::BlockKind::Uint8Array:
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
  case detail::Tag::Uint8Array:
  case detail::Tag::Map:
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
  if (!ready_ || running_) {
    return;
  }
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
  markOffset(processEnv_, workCount, rescan);
  markOffset(processArgv_, workCount, rescan);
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
      break;
    }
    case detail::BlockKind::Property: {
      const detail::PropertyPayload *property = propertyPayload(offset);
      markOffset(property->next, workCount, rescan);
      markValue(property->key, workCount, rescan);
      markValue(property->value, workCount, rescan);
      break;
    }
    case detail::BlockKind::Array:
    case detail::BlockKind::Set: {
      const auto *owner = static_cast<const detail::CollectionPayload *>(
          payload(offset));
      markOffset(owner->values, workCount, rescan);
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
      const auto *function = static_cast<const detail::FunctionPayload *>(
          payload(offset));
      markOffset(function->source, workCount, rescan);
      break;
    }
    case detail::BlockKind::Promise: {
      const auto *promise = static_cast<const detail::PromisePayload *>(
          payload(offset));
      markValue(promise->result, workCount, rescan);
      markValue(promise->onFulfilled, workCount, rescan);
      markValue(promise->onRejected, workCount, rescan);
      markValue(promise->child, workCount, rescan);
      markOffset(promise->nextJob, workCount, rescan);
      break;
    }
    case detail::BlockKind::Error: {
      const auto *error = static_cast<const detail::ErrorPayload *>(
          payload(offset));
      markValue(error->name, workCount, rescan);
      markValue(error->message, workCount, rescan);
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

  for (uint32_t offset = 8; offset < heapUsed_;
       offset += header(offset)->size) {
    detail::BlockHeader *block = header(offset);
    if (block->kind != detail::BlockKind::Free &&
        block->kind != detail::BlockKind::ExternalScratch &&
        block->marked == 0) {
      block->kind = detail::BlockKind::Free;
    }
    block->marked = 0;
  }
  coalesceFreeBlocks();
  allocationDebt_ = 0;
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
      token.type = match('=') ? TokenType::SlashAssign : TokenType::Slash;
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

private:
  const char *source_ = nullptr;
  uint32_t position_ = 0;
  uint32_t end_ = 0;
  LexerCacheEntry *cache_ = nullptr;
  uint16_t cacheMask_ = 0;
  uint32_t sourceOffset_ = 0;

  static bool isIdentifierStart(char c) {
    return c == '_' || c == '$' || (c >= 'a' && c <= 'z') ||
           (c >= 'A' && c <= 'Z');
  }
  static bool isIdentifierPart(char c) {
    return isIdentifierStart(c) || (c >= '0' && c <= '9');
  }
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

} // namespace detail

class Parser {
public:
  enum class FlowKind : uint8_t { Normal, Return, Break, Continue };
  struct Flow {
    FlowKind kind = FlowKind::Normal;
    Value value = {};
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
  };
  struct Expression {
    Value value = {};
    Reference reference = {};
  };
  struct Span {
    uint32_t begin = 0;
    uint32_t end = 0;
  };
  enum class PatternMode : uint8_t { Validate, Declare, DeclareConst, Assign };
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
  bool allowMissingIdentifier_ = false;
  uint8_t statementDepth_ = 0;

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
  bool jumpToBlockEnd(uint32_t begin);
  void rememberBlockEnd(uint32_t begin);
  void skipStatements(uint32_t begin);
  Span skipBody();
  Flow declaration(bool execute, bool consumeEnd = true);
  Flow functionDeclaration(bool execute, bool asyncBody);
  Flow importStatement(bool execute);
  Flow exportStatement(bool execute);
  Flow ifStatement(bool execute);
  Flow whileStatement(bool execute);
  Flow doWhileStatement(bool execute);
  Flow forStatement(bool execute);
  Flow switchStatement(bool execute);
  Flow returnStatement(bool execute);
  Flow tryStatement(bool execute);
  Flow throwStatement(bool execute);
  Span captureStatement();
  Flow executeStatementSpan(Span span, bool loopBody, bool switchBody = false);
  Value executeExpressionSpan(Span span);
  bool requireIterable(Value value);
  bool iterableAt(Value iterable, size_t index, uint32_t &cursor,
                  Value *value) const;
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
  Expression arrowFunction(bool execute,
                           const detail::ParameterSpan *parameters,
                           size_t parameterCount, bool asyncBody = false);
  Expression asyncArrowFunction(bool execute);
  Expression traditionalFunction(bool execute);
  Expression traditionalFunction(bool execute, bool asyncBody,
                                   detail::ParameterSpan *parsedName);
  Expression functionTail(bool execute, bool asyncBody,
                          detail::ParameterSpan name);
  Expression arrayLiteral(bool execute);
  Expression objectLiteral(bool execute);
  Value stringLiteral(const detail::Token &token);
  bool decodeText(uint32_t begin, uint32_t end, char *output, size_t &written);
  Value templateLiteral(const detail::Token &token, bool execute);
  Value applyBinary(detail::TokenType operation, Value left, Value right,
                    bool execute);
  bool store(const Reference &reference, Value value);
  bool holds(const Reference &reference, Value value);
  bool patternAssignmentAhead() const;
  bool pattern(Value value, PatternMode mode, bool execute);
  bool patternLeaf(Value value, PatternMode mode, bool execute);
  bool applyPatternSpan(Span span, Value value, PatternMode mode);
  Value currentValue(const Expression &expression) const {
    return expression.value;
  }
};

inline bool Parser::advance() {
  if (!runtime_.step(source_, token_.start)) {
    return false;
  }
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
         type == T::Function || type == T::Async;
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

inline Value Parser::templateLiteral(const detail::Token &token, bool execute) {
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
                          execute ? runtime_.toStringValue(expression)
                                  : runtime_.undefined()};
    pins.add(parts[partCount - 1U].expression);
    scan = expressionEnd + 1U;
    segmentBegin = scan;
  }
  if (runtime_.error_.message[0] != '\0' || !execute)
    return runtime_.undefined();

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

inline Parser::Expression Parser::arrowFunction(
    bool execute, const detail::ParameterSpan *parameters,
    size_t parameterCount, bool asyncBody) {
  NestingGuard nesting(*this);
  if (!nesting) {
    return {runtime_.undefined()};
  }
  uint32_t bodyStart = token_.start;
  uint32_t bodyEnd = bodyStart;
  bool expressionBody = token_.type != detail::TokenType::LeftBrace;
  const bool outerAsyncBody = asyncBody_;
  asyncBody_ = asyncBody;
  if (!expressionBody) {
    const Span body = skipBody();
    bodyStart = body.begin;
    bodyEnd = body.end;
  } else {
    bodyStart = token_.start;
    assignment(false);
    bodyEnd = token_.start;
  }
  asyncBody_ = outerAsyncBody;
  Expression result;
  result.value = execute && runtime_.error_.message[0] == '\0'
                     ? runtime_.makeFunction(sourceOffset_, bodyStart, bodyEnd,
                                             parameters, parameterCount,
                                             expressionBody, asyncBody)
                     : runtime_.undefined();
  return result;
}

inline Parser::Expression Parser::asyncArrowFunction(bool execute) {
  using T = detail::TokenType;
  advance(); // async
  detail::ParameterSpan parameters[16];
  size_t count = 0;
  if (token_.newlineBefore) {
    syntax(ErrorCode{59});
    return {runtime_.undefined()};
  }
  if (identifierToken(token_.type) && peekType() == T::Arrow) {
    parameters[count++] = {token_.start,
                           static_cast<uint16_t>(token_.length), 0};
    advance();
  } else if (accept(T::LeftParen)) {
    if (token_.type != T::RightParen) {
      while (true) {
        if (count >= sizeof(parameters) / sizeof(parameters[0])) {
          syntax(ErrorCode{62});
          break;
        }
        const bool rest = accept(T::Ellipsis);
        const uint32_t begin = token_.start;
        if (!pattern(runtime_.undefined(), PatternMode::Declare, false)) {
          syntax(ErrorCode{62});
          break;
        }
        const uint32_t length = token_.start - begin;
        if (length > UINT16_MAX) {
          syntax(ErrorCode{62});
          break;
        }
        parameters[count++] = {begin, static_cast<uint16_t>(length),
                               static_cast<uint16_t>(rest)};
        if (rest) {
          if (token_.type != T::RightParen)
            syntax(ErrorCode{227});
          break;
        }
        if (!accept(T::Comma))
          break;
      }
    }
    expect(T::RightParen, ErrorCode{53});
  } else {
    syntax(ErrorCode{62});
    return {runtime_.undefined()};
  }
  expect(T::Arrow, ErrorCode{60});
  return arrowFunction(execute, parameters, count, true);
}

inline Parser::Expression Parser::traditionalFunction(bool execute) {
  return traditionalFunction(execute, false, nullptr);
}

inline Parser::Expression
Parser::traditionalFunction(bool execute, bool asyncBody,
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
  return functionTail(execute, asyncBody, name);
}

// Parses the parameter list and body shared by functions and object methods.
inline Parser::Expression
Parser::functionTail(bool execute, bool asyncBody, detail::ParameterSpan name) {
  if (!expect(detail::TokenType::LeftParen, ErrorCode{50})) {
    return {runtime_.undefined()};
  }
  detail::ParameterSpan parameters[16];
  size_t parameterCount = 0;
  if (token_.type != detail::TokenType::RightParen) {
    while (true) {
      if (parameterCount >= sizeof(parameters) / sizeof(parameters[0])) {
        syntax(ErrorCode{52});
        break;
      }
      const bool rest = accept(detail::TokenType::Ellipsis);
      const uint32_t begin = token_.start;
      if (!pattern(runtime_.undefined(), PatternMode::Declare, false)) {
        syntax(ErrorCode{51});
        break;
      }
      const uint32_t length = token_.start - begin;
      if (length > UINT16_MAX) {
        syntax(ErrorCode{52});
        break;
      }
      parameters[parameterCount++] = {
          begin, static_cast<uint16_t>(length), static_cast<uint16_t>(rest)};
      if (rest) {
        if (token_.type != detail::TokenType::RightParen)
          syntax(ErrorCode{227});
        break;
      }
      if (!accept(detail::TokenType::Comma))
        break;
    }
  }
  expect(detail::TokenType::RightParen, ErrorCode{53});
  if (token_.type != detail::TokenType::LeftBrace) {
    syntax(ErrorCode{54});
    return {runtime_.undefined()};
  }
  const bool outerAsyncBody = asyncBody_;
  asyncBody_ = asyncBody;
  const Span body = skipBody();
  asyncBody_ = outerAsyncBody;
  return {execute && runtime_.error_.message[0] == '\0'
              ? runtime_.makeFunction(sourceOffset_, body.begin, body.end,
                                      parameters, parameterCount, false,
                                      asyncBody, name)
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
      if (execute && requireIterable(spread.value)) {
        const size_t length = iterableLength(spread.value);
        uint32_t cursor = 0;
        for (size_t i = 0;
             i < length && runtime_.error_.message[0] == '\0'; i++) {
          Value item;
          iterableAt(spread.value, i, cursor, &item);
          runtime_.arrayPush(array, item);
        }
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
    const detail::Token keyToken = token_;
    const char *key = nullptr;
    size_t keyLength = 0;
    Value allocatedKey = runtime_.undefined();
    bool shorthand = false;
    bool asyncMethod = false;
    if (token_.type == detail::TokenType::Async) {
      const detail::TokenType next = peekType();
      asyncMethod = next != detail::TokenType::Colon &&
                    next != detail::TokenType::LeftParen;
      if (asyncMethod)
        advance();
    }
    if (propertyName(token_.type)) {
      key = source_ + token_.start;
      keyLength = token_.length;
      advance();
      shorthand = token_.type != detail::TokenType::Colon &&
                  token_.type != detail::TokenType::LeftParen;
    } else if (accept(detail::TokenType::LeftBracket)) {
      const Value computed = assignment(execute).value;
      expect(detail::TokenType::RightBracket, ErrorCode{55});
      if (execute) {
        allocatedKey = runtime_.toStringValue(computed);
        const StringView view = runtime_.stringView(allocatedKey);
        key = view.data;
        keyLength = view.size;
      }
    } else if (token_.type == detail::TokenType::String) {
      allocatedKey = execute ? stringLiteral(token_) : runtime_.undefined();
      if (execute) {
        const StringView view = runtime_.stringView(allocatedKey);
        key = view.data;
        keyLength = view.size;
      }
      advance();
    } else if (token_.type == detail::TokenType::Number) {
      char numericKey[32];
      const int count =
          std::snprintf(numericKey, sizeof(numericKey), "%.15g", token_.number);
      allocatedKey = execute
                         ? runtime_.makeString(numericKey,
                                               count > 0 ? size_t(count) : 0)
                         : runtime_.undefined();
      if (execute) {
        const StringView view = runtime_.stringView(allocatedKey);
        key = view.data;
        keyLength = view.size;
      }
      advance();
    } else {
      syntax(ErrorCode{56});
      break;
    }

    Value propertyValue = runtime_.undefined();
    if (asyncMethod || token_.type == detail::TokenType::LeftParen) {
      propertyValue = functionTail(execute, asyncMethod, {}).value;
    } else if (shorthand && !identifierToken(keyToken.type)) {
      syntax(ErrorCode{56});
    } else if (shorthand) {
      Runtime::NameRef name{source_ + keyToken.start,
                            static_cast<uint16_t>(keyToken.length),
                            sourceOffset_};
      if (execute) {
        const int binding = runtime_.findBinding(name);
        propertyValue = binding >= 0 ? runtime_.bindings_[binding].value
                                     : runtime_.builtinGlobal(name);
        if (binding < 0 && runtime_.isUndefined(propertyValue))
          syntax(ErrorCode{57});
      }
    } else {
      expect(detail::TokenType::Colon, ErrorCode{58});
      propertyValue = assignment(execute).value;
    }
    if (execute && runtime_.error_.message[0] == '\0') {
      runtime_.objectSet(object, key, keyLength, propertyValue);
    }
    if (!accept(detail::TokenType::Comma)) {
      break;
    }
  }
  expect(detail::TokenType::RightBrace, ErrorCode{49});
  return {object};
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
    return traditionalFunction(execute);
  }
  if (token_.type == T::Async) {
    if (peekType() == T::Function) {
      advance();
      return traditionalFunction(execute, true, nullptr);
    }
    return asyncArrowFunction(execute);
  }
  if (identifierToken(token_.type)) {
    const detail::Token nameToken = token_;
    if (peekType() == T::Arrow) {
      advance();
      expect(T::Arrow, ErrorCode{60});
      const detail::ParameterSpan parameter{
          nameToken.start, static_cast<uint16_t>(nameToken.length), 0};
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
    advance();
    return result;
  }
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
    if (arrow) {
      advance(); // (
      detail::ParameterSpan parameters[16];
      size_t count = 0;
      if (token_.type != T::RightParen) {
        while (true) {
          if (count >= sizeof(parameters) / sizeof(parameters[0])) {
            syntax(ErrorCode{62});
            break;
          }
          const bool rest = accept(T::Ellipsis);
          const uint32_t begin = token_.start;
          if (!pattern(runtime_.undefined(), PatternMode::Declare, false)) {
            syntax(ErrorCode{62});
            break;
          }
          const uint32_t length = token_.start - begin;
          if (length > UINT16_MAX) {
            syntax(ErrorCode{62});
            break;
          }
          parameters[count++] = {begin, static_cast<uint16_t>(length),
                                 static_cast<uint16_t>(rest)};
          if (rest) {
            if (token_.type != T::RightParen)
              syntax(ErrorCode{227});
            break;
          }
          if (!accept(T::Comma))
            break;
        }
      }
      expect(T::RightParen, ErrorCode{53});
      expect(T::Arrow, ErrorCode{60});
      return arrowFunction(execute, parameters, count);
    }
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
      if (propertyName(token_.type)) {
        const detail::Token key = token_;
        advance();
        const Value receiver = result.value;
        result.value = run ? runtime_.getProperty(receiver, source_ + key.start,
                                                  key.length)
                           : runtime_.undefined();
        result.reference.kind = ReferenceKind::Property;
        result.reference.receiver = receiver;
        result.reference.name = {source_ + key.start,
                                 static_cast<uint16_t>(key.length),
                                 sourceOffset_};
        result.reference.numeric = false;
        continue;
      }
      if (token_.type == T::LeftBracket || token_.type == T::LeftParen)
        continue; // Handled below; a short circuit leaves it unexecuted.
      syntax(ErrorCode{65});
      return result;
    }
    if (accept(T::Dot)) {
      if (!propertyName(token_.type)) {
        syntax(ErrorCode{66});
        return result;
      }
      const detail::Token key = token_;
      advance();
      const Value receiver = result.value;
      result.value = execute && !optionalShortCircuit
                         ? runtime_.getProperty(receiver, source_ + key.start,
                                                key.length)
                         : runtime_.undefined();
      result.reference.kind = ReferenceKind::Property;
      result.reference.receiver = receiver;
      result.reference.name = {
          source_ + key.start, static_cast<uint16_t>(key.length), sourceOffset_};
      result.reference.numeric = false;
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
      if (run) {
        runtime_.getIndex(receiver, keyExpression.value, &propertyValue, &name,
                          &index, &numeric);
      }
      result.value = propertyValue;
      result.reference.kind = ReferenceKind::Property;
      result.reference.receiver = receiver;
      result.reference.name = name;
      result.reference.index = index;
      result.reference.numeric = numeric;
      continue;
    }
    if (token_.type == T::LeftParen || constructing) {
      // `new Name` without parentheses still calls the constructor.
      const bool parenthesized = token_.type == T::LeftParen;
      constructing = false;
      const size_t callOffset = token_.start;
      if (parenthesized)
        advance();
      Value arguments[24];
      size_t count = 0;
      Runtime::PinScope pins(runtime_);
      pins.add(result.reference.receiver);
      if (parenthesized && token_.type != T::RightParen) {
        do {
          const bool run = execute && !optionalShortCircuit;
          const bool spread = accept(T::Ellipsis);
          Expression argument = assignment(run);
          if (run) {
            if (spread) {
              if (!appendSpread(argument.value, arguments, count,
                                sizeof(arguments) / sizeof(arguments[0])))
                break;
            } else {
              if (count >= runtime_.options_.maxCallArguments ||
                  count >= sizeof(arguments) / sizeof(arguments[0])) {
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
        result.value = runtime_.callValue(
            result.value,
            result.reference.kind == ReferenceKind::Property
                ? result.reference.receiver
                : runtime_.undefined(),
            arguments, count);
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
  // Constructors are value factories in PocketInkJS; `new` is a compatibility
  // alias and deliberately does not add prototypes or `this` allocation.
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
      typeName = "string";
      break;
    case ValueType::Function:
      typeName = "function";
      break;
    case ValueType::Null:
    case ValueType::Object:
    case ValueType::Array:
    case ValueType::Set:
    case ValueType::Promise:
      typeName = "object";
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
    current = runtime_.bindings_[reference.binding].value;
  } else if (reference.kind == ReferenceKind::Property) {
    current = reference.numeric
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
  const bool declaration = mode == PatternMode::Declare ||
                           mode == PatternMode::DeclareConst;
  detail::Token name;
  Expression target;
  if (declaration) {
    if (!identifierToken(token_.type)) {
      syntax(ErrorCode{73});
      return false;
    }
    name = token_;
    advance();
  } else if (mode == PatternMode::Assign || mode == PatternMode::Validate) {
    target = conditional(execute);
  }

  if (accept(T::Assign)) {
    const bool useDefault = execute && runtime_.isUndefined(value);
    Expression fallback = assignment(useDefault);
    if (useDefault)
      value = fallback.value;
  }
  if (!execute || runtime_.error_.message[0] != '\0')
    return runtime_.error_.message[0] == '\0';

  if (declaration) {
    return runtime_.defineBinding(
        Runtime::NameRef{source_ + name.start,
                         static_cast<uint16_t>(name.length), sourceOffset_},
        value, mode == PatternMode::DeclareConst);
  }
  return store(target.reference, value);
}

inline bool Parser::pattern(Value value, PatternMode mode, bool execute) {
  using T = detail::TokenType;
  NestingGuard nesting(*this);
  if (!nesting)
    return false;

  if (token_.type == T::LeftBracket) {
    if (execute && detail::tagOf(value) != detail::Tag::Array &&
        detail::tagOf(value) != detail::Tag::Set &&
        detail::tagOf(value) != detail::Tag::String &&
        detail::tagOf(value) != detail::Tag::Uint8Array) {
      runtime_.setError(detail::ErrorKind::TypeError,
                        ErrorCode{222}, source_, token_.start);
      return false;
    }
    advance();
    size_t index = 0;
    uint32_t cursor = 0; // Unused: Maps are rejected above.
    while (token_.type != T::RightBracket && token_.type != T::End &&
           runtime_.error_.message[0] == '\0') {
      if (accept(T::Comma)) {
        index++;
        continue;
      }
      if (accept(T::Ellipsis)) {
        Value rest = execute ? runtime_.makeArray() : runtime_.undefined();
        if (execute) {
          const size_t length = iterableLength(value);
          for (size_t i = index;
               i < length && runtime_.error_.message[0] == '\0'; i++) {
            Value item;
            iterableAt(value, i, cursor, &item);
            runtime_.arrayPush(rest, item);
          }
        }
        patternLeaf(rest, mode, execute);
        if (token_.type != T::RightBracket)
          syntax(ErrorCode{227});
        break;
      }
      Value element = runtime_.undefined();
      if (execute)
        iterableAt(value, index, cursor, &element);
      if (!pattern(element, mode, execute))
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
      } else {
        syntax(ErrorCode{56});
        return false;
      }
      advance();
      Value property = execute ? runtime_.getProperty(value, key, keyLength)
                               : runtime_.undefined();
      if (execute && hasRest)
        runtime_.deleteProperty(rest, key, keyLength);
      if (accept(T::Colon)) {
        if (!pattern(property, mode, execute))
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
        if (execute && runtime_.error_.message[0] == '\0') {
          const Runtime::NameRef name{
              source_ + keyToken.start,
              static_cast<uint16_t>(keyToken.length), sourceOffset_};
          if (mode == PatternMode::Declare ||
              mode == PatternMode::DeclareConst) {
            runtime_.defineBinding(name, property,
                                   mode == PatternMode::DeclareConst);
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
  pattern(runtime_.undefined(), PatternMode::Validate, false);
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
    bool matches = false;
    bool supported = true;
    const detail::Tag rightTag = detail::tagOf(right);
    if (rightTag == detail::Tag::BuiltinFunction &&
        static_cast<detail::BuiltinFunction>(detail::payloadOf(right)) ==
            detail::BuiltinFunction::SetConstructor) {
      matches = detail::tagOf(left) == detail::Tag::Set;
    } else if (rightTag == detail::Tag::BuiltinObject) {
      const detail::BuiltinObject constructor =
          static_cast<detail::BuiltinObject>(detail::payloadOf(right));
      const detail::Tag leftTag = detail::tagOf(left);
      switch (constructor) {
      case detail::BuiltinObject::Array:
        matches = leftTag == detail::Tag::Array;
        break;
      case detail::BuiltinObject::Object:
        matches = runtime_.typeOf(left) == ValueType::Object ||
                  runtime_.typeOf(left) == ValueType::Array ||
                  runtime_.typeOf(left) == ValueType::Set ||
                  runtime_.typeOf(left) == ValueType::Promise ||
                  runtime_.typeOf(left) == ValueType::Function;
        break;
      case detail::BuiltinObject::String:
        matches = runtime_.typeOf(left) == ValueType::String;
        break;
      case detail::BuiltinObject::Number:
        matches = runtime_.typeOf(left) == ValueType::Number;
        break;
      case detail::BuiltinObject::Boolean:
        matches = runtime_.typeOf(left) == ValueType::Boolean;
        break;
      case detail::BuiltinObject::Promise:
        matches = leftTag == detail::Tag::Promise;
        break;
      case detail::BuiltinObject::Date:
        matches = leftTag == detail::Tag::Date;
        break;
      case detail::BuiltinObject::Uint8Array:
        matches = leftTag == detail::Tag::Uint8Array;
        break;
      case detail::BuiltinObject::Map:
        matches = leftTag == detail::Tag::Map;
        break;
      case detail::BuiltinObject::Error:
      case detail::BuiltinObject::TypeError:
      case detail::BuiltinObject::RangeError:
      case detail::BuiltinObject::ReferenceError:
      case detail::BuiltinObject::SyntaxError:
      case detail::BuiltinObject::EvalError:
      case detail::BuiltinObject::UriError: {
        matches = leftTag == detail::Tag::Error;
        if (matches && constructor != detail::BuiltinObject::Error) {
          const detail::ErrorPayload *data = runtime_.errorPayload(left);
          const char *expected = detail::errorKindName(
              static_cast<detail::ErrorKind>(
                  static_cast<uint8_t>(constructor) -
                  static_cast<uint8_t>(detail::BuiltinObject::Error)));
          const StringView name =
              data != nullptr ? runtime_.stringView(data->name) : StringView{};
          matches = name.size == std::strlen(expected) &&
                    std::memcmp(name.data, expected, name.size) == 0;
        }
        break;
      }
      default:
        supported = false;
        break;
      }
    } else {
      supported = false;
    }
    if (!supported) {
      runtime_.setError(detail::ErrorKind::TypeError, ErrorCode{230}, source_,
                        token_.start);
      return runtime_.undefined();
    }
    return runtime_.boolean(matches);
  }
  if (operation == T::Less || operation == T::LessEqual ||
      operation == T::Greater || operation == T::GreaterEqual) {
    const int compared = runtime_.compare(left, right);
    bool answer = operation == T::Less      ? compared < 0
                  : operation == T::LessEqual  ? compared <= 0
                  : operation == T::Greater    ? compared > 0
                                               : compared >= 0;
    return runtime_.boolean(answer);
  }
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
    advance();
    terminator();
    if (execute && !loopBody_ && !switchBody_) {
      syntax(ErrorCode{70});
      return {FlowKind::Normal, runtime_.undefined()};
    }
    return {execute ? FlowKind::Break : FlowKind::Normal,
            runtime_.undefined()};
  case T::Continue:
    advance();
    terminator();
    if (execute && !loopBody_) {
      syntax(ErrorCode{71});
      return {FlowKind::Normal, runtime_.undefined()};
    }
    return {execute ? FlowKind::Continue : FlowKind::Normal,
            runtime_.undefined()};
  default: {
    Expression value = sequence(execute);
    terminator();
    return {FlowKind::Normal, value.value};
  }
  }
}

inline detail::SkipSpan *Parser::skipSpan(uint32_t begin) const {
  if (runtime_.skipSpans_ == nullptr)
    return nullptr;
  const uint32_t hash = (sourceOffset_ ^ begin) * UINT32_C(2654435761);
  return &runtime_.skipSpans_[(hash >> 16U) & runtime_.skipSpanMask_];
}

// Moves to the closing brace of the block opened at begin, if it is known.
inline bool Parser::jumpToBlockEnd(uint32_t begin) {
  const detail::SkipSpan *span = skipSpan(begin);
  if (span == nullptr || span->source != sourceOffset_ ||
      span->begin != begin || span->end >= end_)
    return false;
  if (token_.start < span->end) {
    lexer_.seek(span->end);
    advance();
  }
  return true;
}

inline void Parser::rememberBlockEnd(uint32_t begin) {
  detail::SkipSpan *span = skipSpan(begin);
  if (span != nullptr && token_.type == detail::TokenType::RightBrace &&
      runtime_.error_.message[0] == '\0')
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
  Span body{token_.start, 0};
  skipStatements(begin);
  body.end = token_.start;
  expect(detail::TokenType::RightBrace, ErrorCode{49});
  return body;
}

inline Parser::Flow Parser::block(bool execute, bool createScope) {
  const uint32_t begin = token_.start;
  expect(detail::TokenType::LeftBrace, ErrorCode{72});
  const uint16_t marker =
      execute && createScope ? runtime_.enterScope() : runtime_.bindingCount_;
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
  advance(); // let / var / const
  do {
    if (token_.type == detail::TokenType::LeftBracket ||
        token_.type == detail::TokenType::LeftBrace) {
      const uint32_t begin = token_.start;
      pattern(runtime_.undefined(), constant ? PatternMode::DeclareConst
                                             : PatternMode::Declare,
              false);
      const Span span{begin, token_.start};
      if (!accept(detail::TokenType::Assign)) {
        syntax(ErrorCode{74});
        return {FlowKind::Normal, runtime_.undefined()};
      }
      Value value = assignment(execute).value;
      if (execute && runtime_.error_.message[0] == '\0') {
        applyPatternSpan(span, value, constant ? PatternMode::DeclareConst
                                               : PatternMode::Declare);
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
    if (initialized) {
      value = assignment(execute).value;
    } else if (constant) {
      syntax(ErrorCode{74});
      return {FlowKind::Normal, runtime_.undefined()};
    }
    if (execute && runtime_.error_.message[0] == '\0') {
      const Runtime::NameRef name{source_ + nameToken.start,
                                  static_cast<uint16_t>(nameToken.length),
                                  sourceOffset_};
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
  detail::ParameterSpan name;
  Expression function = traditionalFunction(execute, asyncBody, &name);
  if (name.length == 0) {
    syntax(ErrorCode{76});
    return {FlowKind::Normal, runtime_.undefined()};
  }
  if (execute && runtime_.error_.message[0] == '\0') {
    runtime_.defineBinding(
        Runtime::NameRef{source_ + name.start, name.length, sourceOffset_},
        function.value, true);
  }
  accept(detail::TokenType::Semicolon);
  return {FlowKind::Normal, function.value};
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
    Value value = assignment(execute).value;
    terminator();
    if (execute && runtime_.error_.message[0] == '\0')
      runtime_.setModuleExport(sourceOffset_, "default", 7, value);
    return {FlowKind::Normal, value};
  }

  if (token_.type == T::Const || token_.type == T::Let ||
      token_.type == T::Var) {
    const bool constant = token_.type == T::Const;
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
        runtime_.defineBinding(
            Runtime::NameRef{source_ + name.start,
                             static_cast<uint16_t>(name.length), sourceOffset_},
            value, constant)) {
      runtime_.setModuleExport(sourceOffset_, source_ + name.start,
                               name.length, value);
    }
    return {FlowKind::Normal, value};
  }

  if (token_.type == T::Function) {
    detail::ParameterSpan name;
    Expression function = traditionalFunction(execute, false, &name);
    if (name.length == 0) {
      syntax(ErrorCode{244});
      return {FlowKind::Normal, runtime_.undefined()};
    }
    if (execute && runtime_.error_.message[0] == '\0' &&
        runtime_.defineBinding(
            Runtime::NameRef{source_ + name.start, name.length, sourceOffset_},
            function.value, true)) {
      runtime_.setModuleExport(sourceOffset_, source_ + name.start,
                               name.length, function.value);
    }
    accept(T::Semicolon);
    return {FlowKind::Normal, function.value};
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
                                   runtime_.bindings_[binding].value);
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
    if (flow.kind != FlowKind::Break)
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
    Flow flow = executeStatementSpan(body, true);
    if (flow.kind == FlowKind::Return) {
      return flow;
    }
    if (flow.kind == FlowKind::Break) {
      break;
    }
  }
  return {FlowKind::Normal, runtime_.undefined()};
}

inline Parser::Flow Parser::doWhileStatement(bool execute) {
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
    Flow flow = executeStatementSpan(body, true);
    if (flow.kind == FlowKind::Return) {
      return flow;
    }
    if (flow.kind == FlowKind::Break) {
      break;
    }
  } while (runtime_.isTruthy(executeExpressionSpan(condition)) &&
           runtime_.error_.message[0] == '\0');
  return {FlowKind::Normal, runtime_.undefined()};
}

inline bool Parser::requireIterable(Value value) {
  const detail::Tag tag = detail::tagOf(value);
  if (tag == detail::Tag::Array || tag == detail::Tag::Set ||
      tag == detail::Tag::String || tag == detail::Tag::Uint8Array ||
      tag == detail::Tag::Map) {
    return true;
  }
  runtime_.setError(detail::ErrorKind::TypeError, ErrorCode{226}, source_,
                    token_.start);
  return false;
}

inline size_t Parser::iterableLength(Value iterable) const {
  if (detail::tagOf(iterable) == detail::Tag::Array ||
      detail::tagOf(iterable) == detail::Tag::Set) {
    return runtime_.arrayLength(iterable);
  }
  if (detail::tagOf(iterable) == detail::Tag::String) {
    return runtime_.stringView(iterable).size;
  }
  if (detail::tagOf(iterable) == detail::Tag::Uint8Array)
    return runtime_.uint8ArrayLength(iterable);
  return runtime_.objectPropertyCount(iterable); // Map
}

// Items must be read in order from a zero cursor. A Map fills the array already
// in `value`, if any, so a loop that never exposes the pair can reuse it.
inline bool Parser::iterableAt(Value iterable, size_t index, uint32_t &cursor,
                               Value *value) const {
  if (value == nullptr) {
    return false;
  }
  if (detail::tagOf(iterable) == detail::Tag::Array ||
      detail::tagOf(iterable) == detail::Tag::Set) {
    if (index >= runtime_.arrayLength(iterable)) {
      return false;
    }
    *value = runtime_.arrayAt(iterable, index);
    return true;
  }
  if (detail::tagOf(iterable) == detail::Tag::String) {
    const StringView text = runtime_.stringView(iterable);
    if (index >= text.size) {
      return false;
    }
    *value = const_cast<Runtime &>(runtime_).makeString(text.data + index, 1);
    return true;
  }
  if (detail::tagOf(iterable) == detail::Tag::Uint8Array) {
    if (index >= runtime_.uint8ArrayLength(iterable))
      return false;
    *value = runtime_.uint8ArrayAt(iterable, index);
    return true;
  }
  Value key;
  Value item;
  if (!runtime_.nextProperty(iterable, cursor, &key, &item))
    return false;
  if (detail::tagOf(*value) != detail::Tag::Array)
    *value = runtime_.makeArray(2);
  return runtime_.arraySet(*value, 0, key) && runtime_.arraySet(*value, 1, item);
}

inline bool Parser::appendSpread(Value iterable, Value *values, size_t &count,
                                 size_t capacity) {
  if (!requireIterable(iterable))
    return false;
  const size_t length = iterableLength(iterable);
  if (length > capacity - (count < capacity ? count : capacity) ||
      length > runtime_.options_.maxCallArguments -
                   (count < runtime_.options_.maxCallArguments
                        ? count
                        : runtime_.options_.maxCallArguments)) {
    syntax(ErrorCode{64});
    return false;
  }
  uint32_t cursor = 0;
  for (size_t i = 0; i < length; i++) {
    if (!iterableAt(iterable, i, cursor, &values[count]))
      return false;
    count++;
  }
  return true;
}

// for...in keys: object properties in insertion order, or decimal indexes.
inline size_t Parser::keyCount(Value iterable) const {
  switch (detail::tagOf(iterable)) {
  case detail::Tag::Object:
    return runtime_.objectPropertyCount(iterable);
  case detail::Tag::Array:
    return runtime_.arrayLength(iterable);
  case detail::Tag::Uint8Array:
    return runtime_.uint8ArrayLength(iterable);
  case detail::Tag::String:
    return runtime_.stringView(iterable).size;
  default:
    return 0;
  }
}

inline bool Parser::keyAt(Value iterable, size_t index, uint32_t &cursor,
                          Value *key) {
  if (detail::tagOf(iterable) == detail::Tag::Object) {
    Value ignored;
    return runtime_.nextProperty(iterable, cursor, key, &ignored);
  }
  *key = runtime_.toStringValue(
      runtime_.number(static_cast<double>(index)));
  return runtime_.error_.message[0] == '\0';
}

inline Parser::Flow Parser::forStatement(bool execute) {
  using T = detail::TokenType;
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
    if (destructuringInit) {
      destructuringPattern.begin = token_.start;
      pattern(runtime_.undefined(), declarationConst
                                        ? PatternMode::DeclareConst
                                        : PatternMode::Declare,
              false);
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
      Value iterable = assignment(execute).value;
      if (execute && !enumerateKeys)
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
        for (size_t i = 0; i < length &&
                           runtime_.error_.message[0] == '\0';
             i++) {
          if (!destructuringInit)
            item = Value{}; // The script may keep the previous Map pair.
          if (enumerateKeys ? !keyAt(iterable, i, cursor, &item)
                            : !iterableAt(iterable, i, cursor, &item)) {
            break;
          }
          uint16_t iterationMarker = runtime_.bindingCount_;
          if (destructuringInit) {
            iterationMarker = runtime_.enterScope();
            applyPatternSpan(destructuringPattern, item,
                             declarationConst ? PatternMode::DeclareConst
                                              : PatternMode::Declare);
          } else {
            runtime_.bindings_[binding].value = runtime_.share(item);
          }
          Flow flow = executeStatementSpan(body, true);
          if (destructuringInit)
            runtime_.leaveScope(iterationMarker);
          if (flow.kind == FlowKind::Return) {
            result = flow;
            break;
          }
          if (flow.kind == FlowKind::Break) {
            break;
          }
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
    Value iterable = assignment(execute).value;
    if (execute && !enumerateKeys)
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
    for (size_t i = 0; execute && binding >= 0 && i < length &&
                       runtime_.error_.message[0] == '\0';
         i++) {
      Value item;
      if (enumerateKeys ? !keyAt(iterable, i, cursor, &item)
                        : !iterableAt(iterable, i, cursor, &item)) {
        break;
      }
      if (!runtime_.assignBinding(static_cast<size_t>(binding), item))
        break;
      Flow flow = executeStatementSpan(body, true);
      if (flow.kind == FlowKind::Return) {
        result = flow;
        break;
      }
      if (flow.kind == FlowKind::Break)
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
      Flow flow = executeStatementSpan(body, true);
      if (flow.kind == FlowKind::Return) {
        result = flow;
        break;
      }
      if (flow.kind == FlowKind::Break) {
        break;
      }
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
  if (!expect(T::Catch, ErrorCode{73}))
    return {FlowKind::Normal, runtime_.undefined()};

  detail::Token catchName;
  bool hasCatchName = false;
  if (accept(T::LeftParen)) {
    if (!identifierToken(token_.type)) {
      syntax(ErrorCode{73});
      return {FlowKind::Normal, runtime_.undefined()};
    }
    catchName = token_;
    hasCatchName = true;
    advance();
    expect(T::RightParen, ErrorCode{53});
  }
  if (token_.type != T::LeftBrace) {
    syntax(ErrorCode{72});
    return {FlowKind::Normal, runtime_.undefined()};
  }
  const Span catchBody = captureStatement();
  if (!execute || runtime_.error_.message[0] != '\0')
    return {FlowKind::Normal, runtime_.undefined()};

  Flow result = executeStatementSpan(tryBody, loopBody_, switchBody_);
  if (runtime_.error_.message[0] == '\0')
    return result;

  Value exception = runtime_.takeFailure();
  if (runtime_.error_.message[0] != '\0')
    return {FlowKind::Normal, runtime_.undefined()};
  const uint16_t marker = runtime_.enterScope();
  if (hasCatchName) {
    runtime_.defineBinding(
        Runtime::NameRef{source_ + catchName.start,
                         static_cast<uint16_t>(catchName.length), sourceOffset_},
        exception, false);
  }
  if (runtime_.error_.message[0] == '\0')
    result = executeStatementSpan(catchBody, loopBody_, switchBody_);
  runtime_.leaveScope(marker);
  return result;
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
  beginExecution();
  const uint32_t savedSource = activeSource_;
  activeSource_ = sourceBlock;
  Parser parser(*this, sourceBlock, 0, static_cast<uint32_t>(length));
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
  beginExecution();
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
  beginExecution();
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
  beginExecution();
  Value result = callValue(function, undefined(), args, argc);
  lastResult_ = share(result);
  running_ = false;
  popRoots(static_cast<uint16_t>(temporaryRootCount_ - rootStart));
  collectGarbageIfNeeded();
  return {error_.message[0] == '\0',
          error_.message[0] == '\0' ? result : undefined()};
}

inline Value Runtime::callValue(Value function, Value receiver,
                                const Value *args, size_t argc) {
  if (argc > options_.maxCallArguments) {
    return fail(ErrorCode{64});
  }
  const detail::Tag tag = detail::tagOf(function);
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
    return callBuiltin(
        static_cast<detail::BuiltinFunction>(detail::payloadOf(function)),
        receiver, args, argc);
  }
  if (tag == detail::Tag::BuiltinObject) {
    const detail::BuiltinObject constructor =
        static_cast<detail::BuiltinObject>(detail::payloadOf(function));
    switch (constructor) {
    case detail::BuiltinObject::Array: {
      if (argc == 1 && isNumber(args[0])) {
        const double requested = toNumber(args[0]);
        if (!std::isfinite(requested) || requested < 0 ||
            requested > UINT32_MAX || std::floor(requested) != requested) {
          return fail(ErrorCode{89});
        }
        Value array = makeArray(static_cast<size_t>(requested));
        if (requested > 0) {
          arraySet(array, static_cast<size_t>(requested) - 1U, undefined());
        }
        return array;
      }
      Value array = makeArray(argc);
      for (size_t i = 0; i < argc; i++) {
        arrayPush(array, args[i]);
      }
      return array;
    }
    case detail::BuiltinObject::Uint8Array: {
      if (argc == 0)
        return makeUint8Array();
      if (isNumber(args[0])) {
        const double requested = toNumber(args[0]);
        if (!std::isfinite(requested) || requested < 0 ||
            requested > UINT32_MAX || std::floor(requested) != requested)
          return fail(ErrorCode{89});
        return makeUint8Array(static_cast<size_t>(requested));
      }
      return callBuiltin(detail::BuiltinFunction::Uint8ArrayFrom,
                         undefined(), args, 1);
    }
    case detail::BuiltinObject::Map: {
      Value map = makeMap();
      if (argc == 0 || isUndefined(args[0]))
        return map;
      const detail::Tag sourceTag = detail::tagOf(args[0]);
      if (sourceTag == detail::Tag::Map) {
        copyObjectProperties(map, args[0]);
        return map;
      }
      if (sourceTag != detail::Tag::Array && sourceTag != detail::Tag::Set)
        return fail(ErrorCode{247});
      for (size_t i = 0;
           i < arrayLength(args[0]) && error_.message[0] == '\0'; i++) {
        const Value entry = arrayAt(args[0], i);
        if (detail::tagOf(entry) != detail::Tag::Array ||
            arrayLength(entry) < 2)
          return fail(ErrorCode{101});
        mapSet(map, arrayAt(entry, 0), arrayAt(entry, 1));
      }
      return map;
    }
    case detail::BuiltinObject::Object:
      if (argc > 0 && (typeOf(args[0]) == ValueType::Object ||
                       typeOf(args[0]) == ValueType::Array ||
                       typeOf(args[0]) == ValueType::Set ||
                       typeOf(args[0]) == ValueType::Promise)) {
        return args[0];
      }
      return makeObject();
    case detail::BuiltinObject::String:
      return argc > 0 ? toStringValue(args[0]) : makeString("");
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
    case detail::BuiltinObject::Math:
    case detail::BuiltinObject::Json:
    case detail::BuiltinObject::Process:
      return fail(ErrorCode{91});
    }
  }
  if (tag != detail::Tag::Function) {
    setError(detail::ErrorKind::TypeError, ErrorCode{92}, nullptr, 0);
    return undefined();
  }
  if (callDepth_ >= options_.maxCallDepth) {
    return fail(ErrorCode{93});
  }
  const uint32_t offset = static_cast<uint32_t>(detail::payloadOf(function));
  if (!validOffset(offset, detail::BlockKind::Function)) {
    return fail(ErrorCode{24});
  }
  const auto *functionData =
      static_cast<const detail::FunctionPayload *>(payload(offset));
  const detail::ParameterSpan *parameters =
      reinterpret_cast<const detail::ParameterSpan *>(functionData + 1);
  const char *source = sourceData(functionData->source);
  if (source == nullptr || functionData->bodyEnd < functionData->bodyStart ||
      functionData->bodyEnd > sourceLength(functionData->source)) {
    return fail(ErrorCode{94});
  }

  const uint16_t savedBindingCount = bindingCount_;
  const uint16_t savedFrameBase = frameBase_;
  const uint16_t savedScopeDepth = scopeDepth_;
  const uint8_t savedParseDepth = parseDepth_;
  const uint32_t savedActiveSource = activeSource_;
  const Value *savedCallArguments = callArguments_;
  const size_t savedCallArgumentCount = callArgumentCount_;
  Value asyncPromise = undefined();
  if (functionData->asyncBody != 0) {
    asyncPromise = makePromise();
    if (isUndefined(asyncPromise)) {
      return asyncPromise;
    }
  }
  frameBase_ = bindingCount_;
  scopeDepth_ = 0;
  parseDepth_ = 0;
  activeSource_ = functionData->source;
  callArguments_ = args;
  callArgumentCount_ = argc;
  callDepth_++;
  if (functionData->name.length > 0 &&
      functionData->name.start + functionData->name.length <=
          sourceLength(functionData->source)) {
    defineBinding(NameRef{source + functionData->name.start,
                          functionData->name.length, functionData->source},
                  function, true);
  }
  scopeDepth_ = 1; // Parameters and locals may reuse the function's own name.
  for (size_t i = 0; i < functionData->parameterCount; i++) {
    const detail::ParameterSpan &parameter = parameters[i];
    if (parameter.start + parameter.length > sourceLength(functionData->source)) {
      setError(ErrorCode{95}, nullptr, 0);
      break;
    }
    Parser binder(*this, functionData->source, parameter.start,
                  parameter.start + parameter.length, true, false,
                  functionData->asyncBody != 0);
    Value parameterValue = i < argc ? args[i] : undefined();
    if (parameter.reserved != 0) {
      parameterValue = makeArray(argc > i ? argc - i : 0);
      for (size_t argumentIndex = i;
           argumentIndex < argc && error_.message[0] == '\0';
           argumentIndex++) {
        arrayPush(parameterValue, args[argumentIndex]);
      }
    }
    if (!binder.pattern(parameterValue,
                        Parser::PatternMode::Declare, true)) {
      break;
    }
  }

  Value result = undefined();
  if (error_.message[0] == '\0') {
    Parser parser(*this, functionData->source, functionData->bodyStart,
                  functionData->bodyEnd, true, false,
                  functionData->asyncBody != 0);
    if (functionData->expressionBody != 0) {
      result = parser.expression(true);
    } else {
      Parser::Flow flow = parser.program(true);
      if (flow.kind == Parser::FlowKind::Return) {
        result = flow.value;
      }
    }
  }
  bindingCount_ = savedBindingCount;
  frameBase_ = savedFrameBase;
  scopeDepth_ = savedScopeDepth;
  parseDepth_ = savedParseDepth;
  activeSource_ = savedActiveSource;
  callArguments_ = savedCallArguments;
  callArgumentCount_ = savedCallArgumentCount;
  callDepth_--;
  if (functionData->asyncBody != 0) {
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

  switch (function) {
  case B::Require:
    if (argc != 1)
      return fail(ErrorCode{234});
    return requireModule(argument(0), activeSource_);
  case B::SetConstructor: {
    Value set = makeSet();
    const Value source = argument(0);
    if (detail::tagOf(source) == detail::Tag::Array ||
        detail::tagOf(source) == detail::Tag::Set) {
      const size_t length = arrayLength(source);
      for (size_t i = 0; i < length; i++) {
        collectionPush(set, arrayAt(source, i), true);
      }
    } else if (detail::tagOf(source) == detail::Tag::Uint8Array) {
      for (size_t i = 0; i < uint8ArrayLength(source); i++)
        collectionPush(set, uint8ArrayAt(source, i), true);
    } else if (isString(source)) {
      const StringView text = stringView(source);
      for (size_t i = 0; i < text.size; i++)
        collectionPush(set, makeString(text.data + i, 1), true);
    } else if (!isUndefined(source)) {
      return fail(ErrorCode{96});
    }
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
    return boolean(detail::tagOf(argument(0)) == detail::Tag::Array);
  case B::ArrayFrom: {
    const Value source = argument(0);
    if (detail::tagOf(source) == detail::Tag::Map)
      return callBuiltin(B::MapEntries, source, nullptr, 0);
    Value result = makeArray();
    if (detail::tagOf(source) == detail::Tag::Array ||
        detail::tagOf(source) == detail::Tag::Set) {
      for (size_t i = 0; i < arrayLength(source); i++)
        arrayPush(result, arrayAt(source, i));
    } else if (detail::tagOf(source) == detail::Tag::Uint8Array) {
      for (size_t i = 0; i < uint8ArrayLength(source); i++)
        arrayPush(result, uint8ArrayAt(source, i));
    } else if (isString(source)) {
      const StringView text = stringView(source);
      for (size_t i = 0; i < text.size; i++)
        arrayPush(result, makeString(text.data + i, 1));
    } else {
      return fail(ErrorCode{98});
    }
    return result;
  }
  case B::Uint8ArrayFrom: {
    const Value source = argument(0);
    const detail::Tag tag = detail::tagOf(source);
    size_t length = 0;
    if (tag == detail::Tag::Array || tag == detail::Tag::Set)
      length = arrayLength(source);
    else if (tag == detail::Tag::Uint8Array)
      length = uint8ArrayLength(source);
    else if (tag == detail::Tag::String)
      length = stringView(source).size;
    else
      return fail(ErrorCode{246});
    const Value mapper = argument(1);
    if (!isUndefined(mapper) && !isCallable(mapper))
      return fail(ErrorCode{111});
    Value result = makeUint8Array(length);
    for (size_t i = 0; i < length && error_.message[0] == '\0'; i++) {
      Value item = undefined();
      if (tag == detail::Tag::Array || tag == detail::Tag::Set)
        item = arrayAt(source, i);
      else if (tag == detail::Tag::Uint8Array)
        item = uint8ArrayAt(source, i);
      else
        item = makeString(stringView(source).data + i, 1);
      if (isCallable(mapper)) {
        Value mapperArgs[2] = {item, number(static_cast<double>(i))};
        item = callValue(mapper, undefined(), mapperArgs, 2);
      }
      uint8ArraySet(result, i, item);
    }
    return result;
  }
  case B::Uint8ArrayOf: {
    Value result = makeUint8Array(argc);
    for (size_t i = 0; i < argc; i++)
      uint8ArraySet(result, i, args[i]);
    return result;
  }
  case B::Uint8ArraySet: {
    if (!requireReceiver(detail::Tag::Uint8Array, ErrorCode{107}))
      return undefined();
    const Value source = argument(0);
    const detail::Tag tag = detail::tagOf(source);
    size_t length = 0;
    if (tag == detail::Tag::Array || tag == detail::Tag::Set)
      length = arrayLength(source);
    else if (tag == detail::Tag::Uint8Array)
      length = uint8ArrayLength(source);
    else if (tag == detail::Tag::String)
      length = stringView(source).size;
    else
      return fail(ErrorCode{246});
    const double rawOffset = argc > 1 ? toNumber(args[1]) : 0;
    if (!std::isfinite(rawOffset) || rawOffset < 0 ||
        std::floor(rawOffset) != rawOffset ||
        rawOffset > static_cast<double>(uint8ArrayLength(receiver)) ||
        length > uint8ArrayLength(receiver) -
                     static_cast<size_t>(rawOffset))
      return fail(ErrorCode{89});
    const size_t offset = static_cast<size_t>(rawOffset);
    for (size_t i = 0; i < length; i++) {
      Value item = tag == detail::Tag::Uint8Array
                       ? uint8ArrayAt(source, i)
                   : (tag == detail::Tag::Array || tag == detail::Tag::Set)
                       ? arrayAt(source, i)
                       : makeString(stringView(source).data + i, 1);
      uint8ArraySet(receiver, offset + i, item);
    }
    return undefined();
  }
  case B::Uint8ArraySlice: {
    if (!requireReceiver(detail::Tag::Uint8Array, ErrorCode{107}))
      return undefined();
    const size_t length = uint8ArrayLength(receiver);
    const size_t begin = argc > 0
                             ? normalizedIndex(toNumber(args[0]), length, false)
                             : 0;
    size_t end = argc > 1 ? normalizedIndex(toNumber(args[1]), length, true)
                          : length;
    if (end < begin)
      end = begin;
    Value result = makeUint8Array(end - begin);
    const detail::Uint8ArrayPayload *source = uint8ArrayPayload(receiver);
    detail::Uint8ArrayPayload *target = uint8ArrayPayload(result);
    if (target != nullptr && end > begin)
      std::memcpy(uint8ArrayData(target), uint8ArrayData(source) + begin,
                  end - begin);
    return result;
  }
  case B::Uint8ArrayFill: {
    if (!requireReceiver(detail::Tag::Uint8Array, ErrorCode{107}))
      return undefined();
    const size_t length = uint8ArrayLength(receiver);
    const size_t begin = argc > 1
                             ? normalizedIndex(toNumber(args[1]), length, false)
                             : 0;
    const size_t end = argc > 2
                           ? normalizedIndex(toNumber(args[2]), length, true)
                           : length;
    const uint8_t byte = static_cast<uint8_t>(
        detail::toUint32(toNumber(argument(0))) & 0xffU);
    if (end > begin)
      std::memset(uint8ArrayData(uint8ArrayPayload(receiver)) + begin, byte,
                  end - begin);
    return receiver;
  }
  case B::MapGet:
  case B::MapHas:
  case B::MapDelete: {
    if (!requireReceiver(detail::Tag::Map, ErrorCode{107}))
      return undefined();
    Value keyValue = toStringValue(argument(0));
    const StringView key = stringView(keyValue);
    const int found = findProperty(receiver, key.data, key.size);
    if (function == B::MapHas)
      return boolean(found != 0);
    if (function == B::MapDelete) {
      if (found == 0)
        return boolean(false);
      deleteProperty(receiver, key.data, key.size);
      return boolean(true);
    }
    return found != 0
               ? propertyPayload(static_cast<uint32_t>(found))->value
               : undefined();
  }
  case B::MapSet:
    if (!requireReceiver(detail::Tag::Map, ErrorCode{107}))
      return undefined();
    mapSet(receiver, argument(0), argument(1));
    return receiver;
  case B::MapClear: {
    if (!requireReceiver(detail::Tag::Map, ErrorCode{107}))
      return undefined();
    const uint32_t offset =
        static_cast<uint32_t>(detail::payloadOf(receiver));
    auto *map = static_cast<detail::ObjectPayload *>(payload(offset));
    uint32_t property = map->firstProperty;
    map->firstProperty = 0;
    renewObjectIdentity(map);
    while (property != 0 &&
           validOffset(property, detail::BlockKind::Property)) {
      propertyPayload(property)->key = undefined();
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
    return result;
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
      callValue(argument(0), undefined(), callbackArgs, 3);
    }
    return undefined();
  }
  case B::ProcessCwd:
    return processCwd();
  case B::ProcessNextTick: {
    if (!isCallable(argument(0)))
      return fail(ErrorCode{111});
    Value job = makePromise();
    detail::PromisePayload *data = promisePayload(job);
    if (data == nullptr)
      return undefined();
    data->state = 1;
    data->onFulfilled = argument(0);
    data->child = null(); // Non-undefined queue marker; no child Promise needed.
    data->reserved = 2;
    if (argc > 1) {
      data->result = makeArray(argc - 1U);
      for (size_t i = 1; i < argc; i++)
        arrayPush(data->result, args[i]);
    }
    queuePromiseReaction(job);
    return undefined();
  }
  case B::ObjectKeys:
  case B::ObjectValues:
  case B::ObjectEntries: {
    const Value object = argument(0);
    if (detail::tagOf(object) != detail::Tag::Object)
      return fail(ErrorCode{10});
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
    Value target = argument(0);
    if (detail::tagOf(target) != detail::Tag::Object) {
      return fail(ErrorCode{99});
    }
    for (size_t sourceIndex = 1; sourceIndex < argc; sourceIndex++) {
      if (detail::tagOf(args[sourceIndex]) == detail::Tag::Object)
        copyObjectProperties(target, args[sourceIndex]);
    }
    return target;
  }
  case B::ObjectHasOwn: {
    const Value object = argument(0);
    if (detail::tagOf(object) != detail::Tag::Object) {
      return boolean(false);
    }
    Value key = toStringValue(argument(1));
    const StringView text = stringView(key);
    return boolean(findProperty(object, text.data, text.size) != 0);
  }
  case B::ObjectFromEntries: {
    const Value entries = argument(0);
    if (detail::tagOf(entries) != detail::Tag::Array &&
        detail::tagOf(entries) != detail::Tag::Set) {
      return fail(ErrorCode{100});
    }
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
    const Value target = argument(0);
    const Value descriptor = argument(2);
    if (detail::tagOf(target) != detail::Tag::Object ||
        detail::tagOf(descriptor) != detail::Tag::Object) {
      setError(detail::ErrorKind::TypeError, ErrorCode{231}, nullptr, 0);
      return undefined();
    }
    Value keyValue = toStringValue(argument(1));
    const StringView key = stringView(keyValue);
    const Value value = objectGet(descriptor, "value", 5);
    objectSet(target, key.data, key.size, value);
    return target;
  }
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
    size_t total = 0;
    for (size_t i = 0; i < arrayLength(receiver); i++) {
      if (i > 0)
        total += separator.size;
      total += format(arrayAt(receiver, i), nullptr, 0);
    }
    char *out = nullptr;
    Value result = makeStringBuffer(total, &out);
    size_t at = 0;
    for (size_t i = 0; out != nullptr && i < arrayLength(receiver); i++) {
      if (i > 0) {
        std::memcpy(out + at, separator.data, separator.size);
        at += separator.size;
      }
      at += format(arrayAt(receiver, i), out + at, total - at + 1U);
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
      if (detail::tagOf(args[i]) == detail::Tag::Array) {
        for (size_t n = 0; n < arrayLength(args[i]); n++)
          arrayPush(result, arrayAt(args[i], n));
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
      Value callbackResult = callValue(argument(0), undefined(), callbackArgs, 3);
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
    if (!requireReceiver(detail::Tag::Array,
                         ErrorCode{119}))
      return undefined();
    Value result = makeArray(arrayLength(receiver));
    for (size_t i = 0; i < arrayLength(receiver); i++) {
      if (function == B::ArrayEntries) {
        Value entry = makeArray(2);
        arrayPush(entry, number(static_cast<double>(i)));
        arrayPush(entry, arrayAt(receiver, i));
        arrayPush(result, entry);
      } else {
        arrayPush(result, function == B::ArrayKeys
                              ? number(static_cast<double>(i))
                              : arrayAt(receiver, i));
      }
    }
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
      if (isTruthy(callValue(argument(0), undefined(), callbackArgs, 3)))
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
                  callValue(argument(0), undefined(), callbackArgs, 3));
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
    values->length = 0;
    return undefined();
  }
  case B::SetValues: {
    if (!requireReceiver(detail::Tag::Set, ErrorCode{129}))
      return undefined();
    Value result = makeArray(arrayLength(receiver));
    for (size_t i = 0; i < arrayLength(receiver); i++)
      arrayPush(result, arrayAt(receiver, i));
    return result;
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
    return result;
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
  case B::PromiseThen:
    return promiseThen(receiver, argument(0), argument(1));
  case B::PromiseCatch:
    return promiseThen(receiver, undefined(), argument(0));
  case B::PromiseFinally: {
    if (!isCallable(argument(0)))
      return fail(ErrorCode{131});
    Value child = promiseThen(receiver, argument(0), argument(0));
    detail::PromisePayload *data = promisePayload(receiver);
    if (data != nullptr)
      data->reserved = 1;
    return child;
  }
  case B::ErrorToString:
    if (!requireReceiver(detail::Tag::Error, ErrorCode{92}))
      return undefined();
    return toStringValue(receiver);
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

  if (function >= B::StringCharAt && function <= B::StringCharCodeAt) {
    if (!requireReceiver(detail::Tag::String, ErrorCode{135}))
      return undefined();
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
    if (function == B::StringSlice || function == B::StringSubstring) {
      size_t begin = argc > 0 ? normalizedIndex(toNumber(args[0]), text.size, false)
                              : 0;
      size_t end = argc > 1 ? normalizedIndex(toNumber(args[1]), text.size, true)
                            : text.size;
      if (function == B::StringSubstring && begin > end) {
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
    if (function == B::StringReplace || function == B::StringReplaceAll) {
      Value replacementValue = toStringValue(argument(1));
      const StringView replacement = stringView(replacementValue);
      size_t matches = 0;
      if (needle.size == 0) {
        matches = function == B::StringReplace ? 1 : text.size + 1U;
      } else {
        for (size_t i = 0; i + needle.size <= text.size;) {
          if (std::memcmp(text.data + i, needle.data, needle.size) == 0) {
            matches++;
            i += needle.size;
            if (function == B::StringReplace)
              break;
          } else {
            i++;
          }
        }
      }
      if (matches == 0)
        return receiver;
      const size_t removed = matches * needle.size;
      if (replacement.size > 0 &&
          matches > (UINT32_MAX - (text.size - removed)) / replacement.size)
        return fail(ErrorCode{139});
      const size_t outputSize = text.size - removed + matches * replacement.size;
      char *output = nullptr;
      Value result = makeStringBuffer(outputSize, &output);
      size_t inputAt = 0, outputAt = 0, replaced = 0;
      while (output != nullptr && inputAt <= text.size && replaced < matches) {
        const bool match = needle.size == 0 ||
                           (inputAt + needle.size <= text.size &&
                            std::memcmp(text.data + inputAt, needle.data,
                                        needle.size) == 0);
        if (match) {
          std::memcpy(output + outputAt, replacement.data, replacement.size);
          outputAt += replacement.size;
          inputAt += needle.size;
          replaced++;
          if (function == B::StringReplace)
            break;
          if (needle.size == 0 && inputAt < text.size)
            output[outputAt++] = text.data[inputAt++];
        } else {
          output[outputAt++] = text.data[inputAt++];
        }
      }
      if (output != nullptr && inputAt < text.size) {
        std::memcpy(output + outputAt, text.data + inputAt,
                    text.size - inputAt);
      }
      return result;
    }
    if (function == B::StringSplit) {
      Value result = makeArray();
      if (argc == 0) {
        arrayPush(result, receiver);
        return result;
      }
      if (needle.size == 0) {
        for (size_t i = 0; i < text.size; i++)
          arrayPush(result, makeString(text.data + i, 1));
        return result;
      }
      size_t begin = 0;
      for (size_t i = 0; i + needle.size <= text.size;) {
        if (std::memcmp(text.data + i, needle.data, needle.size) == 0) {
          arrayPush(result, makeString(text.data + begin, i - begin));
          i += needle.size;
          begin = i;
        } else {
          i++;
        }
      }
      arrayPush(result, makeString(text.data + begin, text.size - begin));
      return result;
    }
  }
  return fail(ErrorCode{140});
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
  const ValueType type = typeOf(value);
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
    const uint32_t identity = static_cast<uint32_t>(detail::payloadOf(value));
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
  const uint32_t identity = static_cast<uint32_t>(detail::payloadOf(value));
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

inline char *Runtime::jsonWrite(Value value, char *out, uint32_t *parents,
                                size_t depth, bool &ok) {
  auto writeText = [&out](const char *text, size_t length) {
    std::memcpy(out, text, length);
    out += length;
  };
  const ValueType type = typeOf(value);
  if (detail::tagOf(value) == detail::Tag::Date) {
    const uint32_t offset = static_cast<uint32_t>(detail::payloadOf(value));
    Value iso = isoDate(
        static_cast<const detail::DatePayload *>(payload(offset))->milliseconds);
    return jsonWrite(iso, out, parents, depth, ok);
  }
  if (type == ValueType::Promise) {
    writeText("{}", 2);
    return out;
  }
  if (type == ValueType::String) {
    *out++ = '"';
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
          *out++ = '\\';
          *out++ = 'u';
          *out++ = '0';
          *out++ = '0';
          *out++ = hex[c >> 4U];
          *out++ = hex[c & 15U];
        } else {
          *out++ = static_cast<char>(c);
        }
        break;
      }
    }
    *out++ = '"';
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
    parents[depth] = static_cast<uint32_t>(detail::payloadOf(value));
    *out++ = '[';
    for (size_t i = 0; i < arrayLength(value); i++) {
      if (i > 0)
        *out++ = ',';
      out = jsonWrite(arrayAt(value, i), out, parents, depth + 1U, ok);
    }
    *out++ = ']';
    return out;
  }
  *out++ = '{';
  if (detail::tagOf(value) == detail::Tag::Object) {
    const uint32_t identity = static_cast<uint32_t>(detail::payloadOf(value));
    parents[depth] = identity;
    uint32_t cursor = 0;
    Value key;
    Value item;
    bool first = true;
    while (nextProperty(value, cursor, &key, &item)) {
      if (jsonOmits(item))
        continue;
      if (!first)
        *out++ = ',';
      first = false;
      out = jsonWrite(key, out, parents, depth + 1U, ok);
      *out++ = ':';
      out = jsonWrite(item, out, parents, depth + 1U, ok);
    }
  }
  *out++ = '}';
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
  char *end = jsonWrite(value, output, parents, 0, ok);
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
