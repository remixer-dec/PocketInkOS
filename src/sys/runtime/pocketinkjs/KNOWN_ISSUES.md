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
| Array methods called on an array-like object, `[].push.call({length: 0}, 1)`, throw; jQuery needs them | R | `ArrayPush` E:12714 |
| `Number("12abc")` is 12, `Number("  ")` is NaN: `strtod` remainder is unchecked | R | `toNumber` E:2818 |
| Numbers use `%.15g`: fractions lose digits past the 15th, `1e-7` prints as `1e-07`, `-0` prints `-0` | R | `formatDepth` E:2853 |
| Map keys `1` and `"1"` collide; only objects are told apart | R | `findEntry` E:3683 |
| `Math.round(-2.5)` is -3; `Math.min/max` ignore NaN | R | `MathRound` E:12105, `MathMin` E:12129 |
| `Math.random()` can return exactly 1 | C | `MathRandom` E:12144 |
| `Date.parse` ignores the time zone and reads `.5` as 5 ms | R | `DateParse` E:12198 |
| `var {a} = {a: a}` in a function reads an outer `a`; the plain `var a = a` is right | R | `Parser::declaration` E:10120 |
| `lastIndexOf("")` returns 0 | R | `StringLastIndexOf` E:13504 |
| `sort` caches a raw item pointer; a comparator that grows the array loses the result | R | `ArraySort` E:12910 |

## Unsupported syntax missing from the README

| Syntax | Location |
|---|---|
| `1_000`, `0o17` | `Lexer` E:6695 |
| Escapes in names, `a.\u0275b`: names are compared as source text | `Lexer::scanNext` E:6754 |
| Unicode white space and a leading byte order mark; they read as part of a name | `skipTrivia` E:7137 |

## Async and network

| Issue | | Location |
|---|---|---|
| Unhandled rejections are never reported | R | `adoptPromise` E:5935, `drainJobs` E:6164 |
| Adopted promises root themselves, so they leak if the target never settles | C | `markAndSweep` E:6308 |
| Fetch headers are not checked for CR/LF | C | `queueFetch` A:3662 |
| Without a `Content-Length`, a connection that drops early looks like a complete body; HTTP/1.0 cannot tell them apart | C | `readHttpBody` A:810 |

Certificate checking is not the interpreter's job: the adapter uses
`setInsecure`, and that choice belongs to the system's network layer.

## Optimizations

| Opportunity | Location |
|---|---|
| Script recursion costs about 2.5 KB of native stack per call, 5.3 KB through a loop and an `if` (arm64 `-Os`; not measured on the device), which limits depth within the 30 KiB budget (`POCKETINKJS_STACK_KB` raises it); `primary` and `postfix` have the largest frames | `primary` E:8438, `postfix` E:8639 |
| Pattern and arrow lookahead rescan nested literals at each level | `patternAssignmentAhead` E:9024, `primary` E:8438 |

Heap scans for adopted promises remain while one is pending, in
`refreshAdoptedPromises` E:6134.

By design, GC inside a callback runs only between loop passes of its outermost
function. A nested function or a chain of array methods that allocates a lot can
still run out of memory on garbage alone.

Heap offsets held by the evaluator are not roots, so new code that calls a script
from the outermost level must root its values or set `collectDepth_` to
`kNeverCollect`.

## Not reviewed

In `A`: sprites and images, audio, and most UI helpers and `installBindings`.
