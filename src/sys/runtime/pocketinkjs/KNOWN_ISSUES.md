# PocketInkJS known issues

Findings from the December 2026 review that are still open, with where to look.
Line numbers drift; search for the function name when they no longer match.
Remove an entry when it is fixed.

`E` = `src/sys/runtime/pocketinkjs/pocketinkjs.h`,
`A` = `src/sys/pocketinkjs_app.cpp`.
**R** = reproduced on a host build, **C** = from reading the code only.

## Correctness

| Issue | | Location |
|---|---|---|
| `undefined >= 0` and `NaN <= 1` are true: `compare()` returns 0 for NaN | R | `compare` E:3771, used by `applyBinary` E:6712 |
| `[1] + [2]` is NaN; `[null].join()` prints `null` | R | `applyBinary` E:6712 |
| `Number("12abc")` is 12, `Number("  ")` is NaN: `strtod` remainder is unchecked | R | `toNumber` E:1919 |
| Numbers use `%.15g`: fractions lose digits past the 15th, `1e-7` prints as `1e-07`, `-0` prints `-0` | R | `formatDepth` E:1954 |
| `Math.round(-2.5)` is -3; `Math.min/max` ignore NaN | R | `MathRound` E:8461, `MathMin` E:8481 |
| `Math.random()` can return exactly 1 | C | `MathRandom` E:8496 |
| `Date.parse` ignores the time zone and reads `.5` as 5 ms | R | `DateParse` E:8550 |
| `lastIndexOf("")` returns 0 | R | `StringLastIndexOf` E:9595 |
| `sort` caches a raw item pointer; a comparator that grows the array loses the result | R | `ArraySort` E:9050 |
| Map keys `1` and `"1"` collide (documented as string-keyed) | R | `MapGet` E:8702 |

## Unsupported syntax missing from the README

| Syntax | Location |
|---|---|
| `1_000`, `0o17`, labels (`break name`) | `Lexer` E:4564, `statement` E:6894 |

## Async and network

| Issue | | Location |
|---|---|---|
| Unhandled rejections are never reported | R | `adoptPromise` E:3978, `drainJobs` E:4131 |
| Adopted promises root themselves, so they leak if the target never settles | C | `collectGarbage` E:4260 |
| Fetch headers are not checked for CR/LF | C | `queueFetch` A:3662 |
| Without a `Content-Length`, a connection that drops early looks like a complete body; HTTP/1.0 cannot tell them apart | C | `readHttpBody` A:810 |

Certificate checking is not the interpreter's job: the adapter uses
`setInsecure`, and that choice belongs to the system's network layer.

## Optimizations

| Opportunity | Location |
|---|---|
| Script recursion costs about 2.5 KB of native stack per call, 5.3 KB through a loop and an `if` (arm64 `-Os`; not measured on the device), which limits depth within the 30 KiB budget (`POCKETINKJS_STACK_KB` raises it); `primary` and `postfix` have the largest frames | `primary` E:5782, `postfix` E:5970 |
| Builtin names go through a binding scan, then a chain of string compares | `findBinding` E:2647, `builtinGlobal` E:2773 |
| Pattern and arrow lookahead rescan nested literals at each level | `patternAssignmentAhead` E:6363, `primary` E:5782 |

Heap scans for adopted promises remain while one is pending, in
`refreshAdoptedPromises` E:4101.

By design, GC cannot run during a callback, so one allocation-heavy callback can
run out of memory on garbage alone.

## Not reviewed

In `A`: sprites and images, audio, and most UI helpers and `installBindings`.
