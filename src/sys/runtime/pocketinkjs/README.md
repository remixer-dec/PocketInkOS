# PocketInkJS embedded runtime

PocketInkJS is a compact JavaScript subset for ESP32 applications. The runtime is
implemented in the adjacent single header, `pocketinkjs.h`; callers provide its
workspace and register native functions. The Files app adapter is implemented
in `src/sys/pocketinkjs_app.cpp`. It targets ESP32 devices with external PSRAM.

JavaScript files on the SD card are opened from Files. Reopening a file
destroys the previous VM and evaluates the new contents, providing the
hot-reload boundary.

## Application lifecycle

Scripts can define these callbacks:

- `onStart()` and `onStop()`
- `onDraw()`
- `onUpdate()`; a truthy return requests a redraw
- `onTouch(event)`, or `onTouchDown`, `onTouchMove`, and `onTouchUp`
- `onMenu`, `onMenuDouble`, `onMenuLong`, and corresponding power callbacks
- `onSave()` and `onRestore(string)`

Touch events contain `type`, `x`, and `y`. Drawing normally belongs in
`onDraw`; touch and timer callbacks update state and return truthy when a
redraw is needed.

Long-pressing MENU requests the shell's standard quit confirmation unless an
`onMenuLong` callback returns a truthy value to handle the press itself.

## Timers, promises, and networking

Use timers instead of `time.delay`:

```js
const timeout = setTimeout(callback, milliseconds, ...args);
const interval = setInterval(callback, milliseconds, ...args);
clearTimeout(timeout);
clearInterval(interval);
```

There are at most 16 active timers. Timer callbacks and Promise continuations
run serially on the app/VM core. The adapter drains up to 32 Promise reactions
after each callback cycle so ordinary chains cannot outgrow the event loop.
Promise handlers run in order, after the current app callback returns or while
it is held by `await`, and only after their Promise resolves or rejects. A pending file picker, capture, or
network request cannot call its `.then(...)` handler early. Hardware and
network work may run elsewhere, but JavaScript handlers always return to the
VM task.
`fetch(url, options?)` returns a Promise and
supports `method`, string `body`, short-string `headers`, `timeout` from
100–30,000 ms, and `maxBytes` from 1–65,536 bytes. Responses provide
`ok`, `status`, `statusText`, `url`, `headers`, `bodyUsed`, `text()`, and
`json()`. HTTP errors resolve with `ok: false`; connection, timeout,
allocation, and size failures reject. Requests use HTTP/1.0, so bodies are
never chunked, and a late, oversized, or cut-short body rejects instead of
resolving with partial data.

Network and TLS work runs on a core-0 worker and never touches VM values.
Settlement returns to the app core. A pending `await` pumps completions and
runs ready Promise handlers, so `await fetch(url).then(...)` settles, but it
holds the current callback, so Promise chains are preferable for responsive
UI code. The older synchronous `http.get(url, maxBytes?)` remains for
compatibility.

Inbound HTTP is session-owned and permissioned. Exact handlers use
`http.server.get/post/put/delete(path, handler)`. A returned object is encoded
as JSON, a returned string is plain text, and
`http.server.response(body, status?, contentType?)` provides an explicit
response. Start listening with
`http.server.listen(port, {staticDir?, username?, password?})`; retry a
`permissions.PENDING` result from `onUpdate` after the system prompt closes.
`network.address()` returns the LAN DHCP address or local hotspot address.
Handlers are synchronous and receive `{method, path, query, contentType, body}`.
Static paths remain below the exact configured directory.

## Host APIs

The runtime exposes `console.log`, `time.millis`, `network.connected`,
`screen.width/height`, `app.id/path`, `app.setWakeLock(enabled)`, and
`app.configGet/configSet`. Diagnostic scripts can sample the allocation-free
`PocketInkJS.heapUsed()`, `PocketInkJS.heapFree()`, and `PocketInkJS.heapPeak()` counters.

UI bindings include text and primitive drawing (`ui.setFont`, text sizing and
color, cursor, `print`, pixels, lines, rectangles, and screen fill), plus:

- `ui.button` and `ui.buttonContains`
- `ui.listTouch`
- `ui.selectDraw` and `ui.selectHit`
- `ui.imagePath` and `ui.imageBuffer` for PNG, JPEG, WebP, and WBMP
- `ui.defineSpritesheet(path, frameWidth, frameHeight, frameCount, rowCount)`
  with `ui.prepareSprite` and `ui.drawSprite`;
  prepared transforms use `ui.FLIP_X`, `FLIP_Y`, and `ROTATE_90/180/270`
- `ui.createLayer` and `ui.drawLayer` cache static black-pixel layers
- `ui.vectorPath` and `ui.vectorString` for SVG
- `ui.qr` for compact QR codes
- system-owned `ui.getKeyboardInput(...)` and `ui.getDateInput(...)` Promises;
  consume modal results with `.then(...)` because VM `await` is synchronous

The reusable keyboard and date-picker components allocate state on demand in
PSRAM and release it when the app exits.

Spritesheet rows and columns are zero-based, and `rowCount` is the number of
sheet rows. Prepare each reused frame once:

```js
const actors = ui.defineSpritesheet("/assets/actors.png", 16, 24, 12, 3)
const goblin = ui.prepareSprite(actors, 1, 2)
const background = ui.createLayer()
ui.drawSprite(goblin, 20, 30, ui.FLIP_X, background)

function onDraw() {
  ui.fillScreen(ui.WHITE)
  ui.drawLayer(background)
  ui.drawSprite(goblin, playerX, playerY, ui.FLIP_X)
}
```

The encoded sheet is decoded once. Prepared frames, lazily generated
flip/quarter-turn variants, integer scale variants, and layers use packed
1-bit PSRAM storage. A 200x200 layer is 5,000 bytes before optional RLE.

## Storage and system services

Storage is bounded and rooted at the SD-card filesystem. The `files` namespace
only owns `files.pick(initialPath?, extensionFilter?)`, which opens the system
Files browser and returns a Promise resolving to a path or `false` on
cancellation. File operations live under the small Node-like `fs` surface.
Methods
without the `Sync` suffix return Promises; their `Sync` counterparts return
the value directly. Promise forms are also available under `fs.promises`:

- `fs.readFile/readFileSync(path, encoding?)` return one string and are limited
  to 65,536 bytes. Supported encoding labels are `utf8`, `utf-8`, `binary`,
  and `buffer`; binary data is represented by a length-preserving string.
- `fs.writeFile/writeFileSync` and `fs.appendFile/appendFileSync` accept a path,
  string data, and optional encoding. They resolve or return a
  `permissions.*` status (`OK`, `PENDING`, `DENIED`, `UNSUPPORTED`, or `ERROR`)
  because a first protected operation may need shell permission.
- `fs.readdir/readdirSync(path, encoding?)` return up to 256 entry names.
- `fs.stat/statSync(path)` return `{size, isFile, isDirectory}`;
  `fs.existsSync(path)` checks regular files.
- `fs.unlink/unlinkSync(path)` resolve or return a `permissions.*` status.

Other services include app launch requests, per-app configuration, GPIO,
environment and CPU temperature snapshots, confirmed Wi-Fi scans, microphone
capture as WAV or signed 16-bit mono PCM Promises, and preloadable/replayable
audio handles. MIDI playback is always available; additional compressed audio
formats follow the firmware edition. All modal UI and captured buffers are
owned by the app API session and released when the script exits.

## Supported language

The subset includes `let`, `const`, `var`, block scope,
named functions, arrows, `async` functions and arrows, closures, hoisting,
`this`, prototypes, classes, arrays, typed arrays, Sets, Maps, objects, computed properties,
optional chaining, nullish coalescing, template literals, common loops with
labels, operators, Proxies, Promises, minimal `async`/`await`, `Math`, JSON, Date, and basic type
constructors. Array and object destructuring works in declarations,
assignments, function parameters, classic `for`, and `for...of`. Patterns may
be nested and use array holes, computed keys, defaults, object shorthand, aliases, and final
rest bindings. Object literals accept methods, `async` methods, getters,
setters, and computed keys. Assigning `array.length` truncates or extends the
array. Spread works in arrays, objects, and calls, and final function
parameters may be rest parameters.

Tagged templates pass their strings, with `raw`, and values to the tag, and
`String.raw` is available. The array of strings is created once per place in the
source, so libraries can recognize a template by it.

Basic `switch`/`case`/`default`, the comma operator, unary `delete` and `void`,
the `in` operator for objects/arrays/strings, tag-based `instanceof`, lazy
function `arguments`, and `typeof` on missing identifiers are supported.
`Object.defineProperty` stores `value`, `get`, `set`, and `enumerable`;
`writable` and `configurable` are ignored. `arguments` is a snapshot array rather than an
alias of named parameters, and deleting a dense array index stores `undefined`
without adding a separate hole bitmap.

`throw` accepts any value. `try` takes `catch`, `finally`, or both; the catch
binding may be a name, a pattern, or left out. `Error`, `TypeError`, `RangeError`, `ReferenceError`,
`SyntaxError`, `EvalError`, and `URIError` expose `name`, `message`, and
`toString()`. Thrown values cross function calls and become Promise rejections
inside async functions, Promise executors, and continuation handlers.

Modules support CommonJS `require`, `exports`, and `module.exports`, plus
side-effect/default/named/namespace imports and simple named/default exports.
Paths may be absolute or use `./` and `../`; `.js` is optional. Imports and
exports are top-level snapshots. Uncached `require()` is limited to top-level
execution, while cached modules may be required anywhere. Packages, JSON,
dynamic imports, and re-exports are unsupported.

Host APIs remain globals for existing apps and can also be imported into a
module-local scope. Import several namespaces from `pocketink`, or import one
through its bare name or explicit `pocketink:` name:

```js
import {ui, app, fs} from "pocketink"
import * as audio from "pocketink:audio"
import files from "files"
```

An imported name may match an existing host global; the local binding shadows
that global only in the importing module. Available namespace modules are
`PocketInkJS`, `app`, `audio`, `console`, `files`, `fs`, `gpio`, `http`,
`network`, `permissions`, `process`, `screen`, `sensors`, `stream`, `time`,
`timers`, and `ui`.

Common collection, object, string, and number helpers are available, including
`map`, `filter`, `reduce`, `sort`, `splice`, `findIndex`, `flat`,
`Object.keys/values/entries/assign/defineProperty/getOwnPropertyDescriptors`,
string padding and trimming,
number finite/integer checks, and `Math.sin/cos/tan/asin/log/exp/atan2`.
Maps provide `get/set/has/delete/clear/keys/values/entries/forEach`. They
compare objects by identity and coerce other keys to strings. `WeakMap` and
`WeakSet` store each entry in its key object, 24 bytes each, so lookups take
constant time and entries are freed together with their key.
`Object.freeze` returns its argument without protecting it, and
`localeCompare` compares bytes. `process` provides mutable `env`, `argv`, `cwd()`, `pid`, and
`nextTick()` through the existing bounded job queue.

`Symbol()`, `Symbol.for()` and the well-known symbols serve as unique property
keys that enumeration, copying and JSON skip. They are marked strings inside, so
turning one into text shows that marker instead of `Symbol(name)`. The engine
itself only calls `Symbol.iterator`.

Declarations are hoisted as in JavaScript: functions can be called before their
declaration, `var` belongs to the whole function, and using `let`, `const`, or a
class too early throws a `ReferenceError`. Destructured `var` names follow `let`
rules.

`for...of`, spread, array patterns, and constructors such as `Set` accept arrays,
strings, Sets, Maps, typed arrays, and objects with a `[Symbol.iterator]`
method; anything else throws a `TypeError`. Only `for...of` reads such an object
step by step, the others collect its values first, and none calls `return()`.
`keys()`, `values()`, `entries()`, and `matchAll()` return arrays with an added
`next()`, which removes and returns the first item.

`Proxy` supports the traps `get`, `set`, `has`, `deleteProperty`, `ownKeys`,
`getOwnPropertyDescriptor`, `defineProperty`, `apply`, and `construct`, and
`Reflect` has the matching functions. A proxy takes 24 bytes, and other objects
pay nothing for the feature. Differences from JavaScript:

- Trap results are not checked against the target.
- Array methods work on a copy and write the changed items back, so the traps
  see fewer steps. `delete proxy.x` runs the `get` trap first.
- Host functions receive the target instead of the proxy.

`parseInt` detects `0x` and, beyond
JavaScript, `0b`. String and template escapes such as `\xE9` and `\u{1F600}`
produce UTF-8 text, so use `Uint8Array` for raw bytes above `0x7F`.

Scripts minified with terser or esbuild run as long as their source stays
within this subset. Top-level names must be kept, since the host looks up
callbacks such as `onDraw` by name.

Promises provide `then/catch/finally` and
`Promise.all/race/allSettled/any`, which take an array or Set. A pending
Promise takes 48 bytes, and so does every handler after its first.

`Uint8Array`, `Int8Array`, `Uint8ClampedArray`, the 16- and 32-bit integer
arrays, `Float32Array`, and `Float64Array` store packed elements and provide
`set/slice/subarray/fill` and the static `from/of`. Views made by `subarray` or
from an `ArrayBuffer` share memory with their source. `DataView` and the other
array methods are missing, and `array.buffer` creates a new `ArrayBuffer` object
over the same bytes on each access unless the array was made from one.

Regex literals and `RegExp` support groups, alternatives, greedy and lazy
repeats, lookahead, `\1`–`\9`, and the flags `g i m s u y`, with up to 15
captures. They work with `test`, `exec`, `match`, `matchAll`, `replace`,
`replaceAll`, `search`, and `split`. Lookbehind, named groups, `\p{}`, and
`\u{}` are missing, `i` covers ASCII letters, and positions count bytes. A
capture in a repeated group keeps its last value. Literals are checked on first
use. Matching counts against `maxSteps` and borrows heap space that grows with
the number of open choices, 1 KB or less for most patterns.

Error stacks and generators are unsupported. Async continuations cannot be fully suspended, and Unicode
support is limited.

### Closures, prototypes, and classes

A closure keeps only the outer variables that its text mentions. Constants are
copied into it. Other variables move to a shared 16-byte cell, so every closure
sees later changes, and `let` loops get a new variable per pass. Global variables
are never captured; functions find them by name. A function literal that is only
passed to a method such as `map()` is freed as soon as the call returns.

`prototype`, `constructor`, `new`, `instanceof`, `call`, `apply`, `bind`, and
`Object.create/getPrototypeOf/setPrototypeOf` work on functions and objects.
Classes support `extends`, `super`, fields, statics, `static` blocks, accessors,
and `#private` members. Methods are stored once, in the prototype.

`Array`, `Map`, `Set`, `Uint8Array`, `Object`, and the Error types can be
extended. Values of these types take fields of their own, and prototypes such as
`Array.prototype` accept new methods; the memory for either is only used once a
script does so. Differences from JavaScript:

- `for...in` lists an object's own fields only.
- `this` is `undefined` in a plain function call and at the top level.
- A private member is only accessible from methods, constructors, fields, and
  arrow functions inside them, not from a nested `function`. `#name in object` is
  unsupported.
- Computed names of instance fields are evaluated for every new object.
- Array methods called on a subclass return plain arrays, and classes do not
  inherit static helpers of built-in types, such as `Array.from`.
- Only names written in the declaration appear in `fn.name`; anonymous functions
  have an empty name. `valueOf` is not used by operators, and `toString` is.
- `super(...)` must be called directly in the constructor.

## JSON parser choices

The built-in DOM parser is the default because it preserves PocketInkJS value
semantics. Firmware can select alternatives independently:

- `POCKETINKJS_DISABLE_BUILTIN_JSON_PARSER=1` removes the built-in reader.
- `PocketInkJS::Options::jsonParse` installs a replacement callback.
- `POCKETINKJS_USE_LIGHTWEIGHT_JSON_PARSER=1` selects the adapter's bounded,
  streaming parser and disables the built-in reader for that translation unit.

The lightweight parser uses bounded key/token buffers and ASCII sanitization;
use the built-in parser when exact long strings, keys, or Unicode payloads are
important.

## Memory and native bindings

An object takes 16 bytes plus 24 per field; field names are shared. A function
takes 40 bytes, plus 8 per parameter and 16 per captured variable. Sizes are
rounded up to 8 bytes.

All script allocations are scoped to the active app. The VM uses an adaptive
PSRAM workspace with a 160 KiB floor and reserves at least 512 KiB or 25% of
free PSRAM for fetch, UI, and system work. Limits are 96 KiB for the entry
source, 32 KiB per imported module, 48 KiB combined imports, 16 cached modules,
and 64 KiB fetch bodies. Values are compact
8-byte tagged values with 32-bit heap offsets, and the runtime uses bounded
mark/sweep GC, parser/call depth, roots, and job work. The VM control object
remains small internal-RAM state.
Strings built with standalone `+=` reuse geometrically grown PSRAM blocks;
aliased or expression-nested assignments retain immutable semantics.

GC runs between callbacks, and between the passes of loops in the outermost
function of a callback or script, once `Options::maxGarbageBytes` (64 KiB in the
adapter) has been allocated, or a quarter of the free tail if that is less, so
`PocketInkJS.heapUsed()` includes garbage that is not collected yet. The ends of
parsed blocks are remembered in `Options::maxSkipSpans` entries, which lets
untaken branches and function bodies be stepped over without parsing them again.

The adapter's limits, including those quoted in this document, are constants in
the configuration block at the top of `src/sys/pocketinkjs_app.cpp`. Engine
defaults live in `PocketInkJS::Options`.

Native code can temporarily borrow free VM workspace with
`runtime.leaseScratch()`:

```cpp
auto lease = runtime.leaseScratch();
PocketInkJS::ScratchAllocator allocator = lease.allocator();
void *buffer = allocator.allocate(allocator.context, bytes, 16);
if (buffer == nullptr)
  return runtime.fail(/* binding-specific error */);
decoder.render(input, buffer, bytes);
allocator.release(allocator.context, buffer);
```

Leases may make multiple aligned allocations. Blocks survive GC, released
blocks are coalesced, and remaining blocks return to the VM when the lease is
destroyed. A lease and its allocator callbacks must not outlive the
`Runtime`, cross runtime-owner cores, or be retained after the lease ends.
Allocation failure returns `nullptr` without setting a runtime error.

A value that native code holds from one call into the runtime to the next must be
kept with `runtime.retain()`. Values used within one native callback are safe.

Register ordinary dotted names with `runtime.bind(...)` and receiver-aware
methods with `runtime.bindMethod(...)`.

Hosts enable modules with `Options::resolveModule`, `Options::readModule`, and
`evalModule(source, length, entryPath)`.

Script execution runs on an app-scoped executor task with a 40 KiB internal
stack; the task and stack are created on launch and released on exit. The
adapter permits up to 24 nested script calls, fewer when complex functions use
up the native stack budget first, while VM data remains in PSRAM. Build with
`POCKETINKJS_STACK_KB=64 bin/app.sh` (or `-DPOCKETINKJS_STACK_KB=64`) for deeper
recursion: the byte budget and call limit grow with it. The stack must fit in
one free block of internal RAM or the script will not start. The executor
keeps recursive parser frames away from Arduino's loop task and allows the
runtime's call-depth and `Options::maxNativeStackBytes` guards to report a normal
error before the native stack canary is reached.

## Error codes

Static interpreter and adapter failures use compact `E001`–`E255` codes.
Codes are one-indexed against `pocketinkjs_errors.txt`; adding a static error
requires running the PocketInkJS error-compaction script so existing numbers stay
stable and the 255-code limit is checked. Dynamic host and parser messages are
not compacted.

If `/misc/js_errors.txt` exists on the SD card, the app reads only the line for
the current compact error and displays its text beside the code. Without the
file, the compact code remains the fallback.

## Credits

PocketInkJS was inspired by [Elk](https://github.com/cesanta/elk), but its
implementation is a from-scratch rewrite made with GPT-5.6-sol:max. It
dramatically extends the supported features and leverages C++ rather than C.
It targets only ESP32 devices with external PSRAM.

## License

PocketInkJS is distributed as a part of PocketInkOS under CC BY-NC-SA 4.0 License
