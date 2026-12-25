#include "sys/runtime/pocketinkjs/pocketinkjs.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace {

[[noreturn]] void fail(const char *message) {
  std::fprintf(stderr, "PocketInkJS test failed: %s\n", message);
  std::exit(1);
}

void require(bool condition, const char *message) {
  if (!condition)
    fail(message);
}

struct Fixture {
  std::vector<uint8_t> workspace;
  PocketInkJS::Runtime runtime;

  explicit Fixture(const PocketInkJS::Options &options = PocketInkJS::Options{},
                   size_t workspaceBytes = 512U * 1024U)
      : workspace(workspaceBytes),
        runtime(workspace.data(), workspace.size(), options) {
    require(runtime.ready(), "runtime did not initialize");
  }

  void evalFails(const char *source, const char *message) {
    require(!runtime.eval(source).ok, message);
  }

  void eval(const char *source) {
    const PocketInkJS::RunResult result = runtime.eval(source);
    if (!result.ok) {
      const PocketInkJS::Error &error = runtime.error();
      std::fprintf(stderr, "L%u:%u %s\n", error.line, error.column,
                   error.message);
      fail("evaluation error");
    }
  }

  double number(const char *name) { return runtime.toNumber(runtime.get(name)); }

  bool boolean(const char *name) {
    return runtime.toBoolean(runtime.get(name));
  }

  void text(const char *name, const char *expected) {
    const PocketInkJS::StringView actual = runtime.stringView(runtime.get(name));
    require(actual.size == std::strlen(expected) &&
                std::memcmp(actual.data, expected, actual.size) == 0,
            name);
  }
};

void jsonFidelity() {
  Fixture f;
  f.eval(R"JS(
const map = new Map()
map.set("a", 1)
const mapText = JSON.stringify({m: map, n: 1})
const omitted = JSON.stringify({a: undefined, b: 1, c: () => 1, d: [undefined, () => 1], e: Date})
const onlyOmitted = JSON.stringify({a: undefined})
const literal = "😀|é|€"
const lone = "\uD83Dx"
const order = JSON.stringify({z: 1, ...{y: 2, x: 3}, w: 4})
const v = JSON.parse('{"t":"\\uD83D\\uDE00\\u0041","u":"\\uDE00"}')
const parsed = v.t + "|" + v.u
let broken = ""
try { JSON.parse('"\\uD83"') } catch (e) { broken = "rejected" }
)JS");
  f.text("mapText", "{\"m\":{},\"n\":1}");
  f.text("omitted", "{\"b\":1,\"d\":[null,null]}");
  f.text("onlyOmitted", "{}");
  f.text("literal", "\xF0\x9F\x98\x80|\xC3\xA9|\xE2\x82\xAC");
  f.text("lone", "\xEF\xBF\xBDx");
  f.text("order", "{\"z\":1,\"y\":2,\"x\":3,\"w\":4}");
  f.text("parsed", "\xF0\x9F\x98\x80" "A|\xEF\xBF\xBD");
  f.text("broken", "rejected");
}

// Settles the oldest request, like a worker completion; the awaited promise is
// further down the chain and depends on script handlers.
struct FakeHost {
  PocketInkJS::RootHandle requests[8] = {};
  size_t count = 0;
  size_t settled = 0;
};

PocketInkJS::Value fakeRequest(PocketInkJS::Runtime &runtime,
                               const PocketInkJS::Value *, size_t, void *data) {
  FakeHost &host = *static_cast<FakeHost *>(data);
  const PocketInkJS::Value promise = runtime.makePromise();
  host.requests[host.count++] = runtime.retain(promise);
  return promise;
}

bool fakePump(PocketInkJS::Runtime &runtime, PocketInkJS::Value promise,
              void *data) {
  FakeHost &host = *static_cast<FakeHost *>(data);
  while (runtime.promiseState(promise) == PocketInkJS::PromiseState::Pending &&
         !runtime.hasPendingJobs()) {
    if (host.settled == host.count)
      return false;
    const PocketInkJS::RootHandle handle = host.requests[host.settled++];
    runtime.settlePromise(runtime.retained(handle),
                          runtime.number(static_cast<double>(host.settled)),
                          false);
    runtime.release(handle);
  }
  return true;
}

void chainedAwait() {
  Fixture plain;
  plain.eval(R"JS(
let value = 0
let caught = ""
async function run() {
  value = await Promise.resolve(1).then(v => v + 1).then(v => Promise.resolve(v * 10))
  try { await Promise.resolve(1).then(v => { throw "bad" }) } catch (e) { caught = e }
  return value
}
run()
)JS");
  require(plain.number("value") == 20, "await runs queued handlers");
  plain.text("caught", "bad");

  FakeHost host;
  PocketInkJS::Options options;
  options.awaitPending = fakePump;
  options.awaitUserData = &host;
  Fixture f(options);
  require(f.runtime.bind("request", fakeRequest, &host), "bind request");
  f.eval(R"JS(
let total = 0
let first = 0
async function load() {
  total = await request().then(a => { first = a; return request().then(b => first * 10 + b) }).then(v => v + 100)
}
load()
let stuck = ""
async function forever() {
  try { await new Promise(() => {}) } catch (e) { stuck = "gave up" }
}
forever()
)JS");
  require(f.number("total") == 112, "await across host and script steps");
  f.text("stuck", "gave up");

  Fixture endless;
  endless.eval(R"JS(
function again() { return Promise.resolve().then(again) }
async function spin() { await again() }
let ended = 0
spin().catch(() => { ended = 1 })
)JS");
  endless.runtime.drainJobs();
  require(endless.runtime.ready(), "endless promise chain is bounded");
}

void literalsAndArrayLength() {
  Fixture f;
  f.eval(R"JS(
const key = "dyn"
let calls = 0
const o = {
  add(a, b = 2) { return a + b },
  async later(v) { return v * 2 },
  [key]: 1,
  [key + calls++]: 2,
  [`m${1 + 1}`](x) { return x + 1 },
  7: "seven",
  "quoted key"() { return "q" },
  last: 3
}
const results = [o.add(1), o.dyn, o.dyn0, o.m2(4), o[7], o["quoted key"](), o.last, calls].join()
let doubled = 0
o.later(21).then(v => { doubled = v })
if (false) { const skipped = {f() { return 1 }, [nope]: nope, async g() {}} }
const a = [1, 2, 3, 4]
a.length = 2
const cut = a.join()
a.length = 0
const empty = a.length
a.push(9)
a.length = 3
const grown = a.length + ":" + a[0] + ":" + a[2]
a.length--
const less = a.length
)JS");
  f.runtime.drainJobs();
  f.text("results", "3,1,2,5,seven,q,3,1");
  require(f.number("doubled") == 42, "async method");
  f.text("cut", "1,2");
  require(f.number("empty") == 0, "array cleared");
  f.text("grown", "3:9:undefined");
  require(f.number("less") == 2, "array length update");
  f.evalFails("a.length = -1", "negative array length");
  f.evalFails("a.length = 1.5", "fractional array length");
  f.evalFails("a.length = '2x'", "text array length");
  f.evalFails("const bad = {f() { return }, g( { }", "broken method");
}

void skippedCode() {
  Fixture f;
  f.eval(R"JS(
function pick(n) {
  if (n === 0) { return "zero" } else if (n === 1) { return "one" }
  switch (n) { case 2: { return "two" } default: if (n > 5) { break } return "few" }
  { { return "many" } }
  return "never"
}
let out = ""
for (let round = 0; round < 3; round++) {
  for (let n = 0; n < 7; n += 2) { if (n === 4) { continue; out += "!" } out += pick(n) + (() => { if (0) { return 1 } return "." })() }
  out += pick(1)
}
)JS");
  f.text("out", "zero.two.many.onezero.two.many.onezero.two.many.one");

  // Skipped code is still checked, on the first pass and after new source.
  f.evalFails("if (false) { let = }", "syntax error in skipped code");
  f.evalFails("function g() { return 1; let = }", "syntax error after return");
  f.eval("const again = (() => { if (true) { return 'ok'; } })()");
  f.text("again", "ok");

  // Stepping over a large block must not cost its tokens again.
  PocketInkJS::Options options;
  options.maxSteps = 60000;
  Fixture budget(options);
  std::vector<char> source;
  const auto append = [&source](const char *text) {
    source.insert(source.end(), text, text + std::strlen(text));
  };
  append("let hits = 0\nfunction u() { for (let i = 0; i < 500; i++) { "
         "if (i < 0) { ");
  for (int i = 0; i < 200; i++)
    append("hits = hits + 1; ");
  append("} hits++; } }");
  require(budget.runtime.eval(source.data(), source.size()).ok, "large block");
  require(budget.runtime.call("u", nullptr, 0).ok, "large block is skipped");
  require(budget.number("hits") == 500, "large block result");
}

void enumeration() {
  Fixture f;
  f.eval(R"JS(
const o = {a: 1, b: 2, c: 3, d: 4}
let seen = ""
for (const k in o) { seen += k; delete o[k]; if (k === "a") { delete o.b } }
o.z = 9
const left = Object.keys(o).join()
const {x, ...rest} = {p: 1, x: 2, q: 3, r: 4}
const restKeys = Object.keys(rest).join()
const assigned = Object.keys(Object.assign({b: 0}, {a: 1, b: 2, c: 3})).join()
const m = new Map([["one", 1], ["two", 2], ["three", 3]])
m.delete("two")
m.set("four", 4)
let mapped = ""
m.forEach((v, k) => { mapped += k + v; m.clear() })
const size = m.size
let index = ""
for (const i in ["x", "y"]) { index += i }
let shared = {k: "v"}
for (let k in shared) { k += "!" }
const intact = Object.keys(shared).join()
)JS");
  f.text("seen", "acd");
  f.text("left", "z");
  f.text("restKeys", "p,q,r");
  f.text("assigned", "b,a,c");
  f.text("mapped", "one1three3four4");
  require(f.number("size") == 0, "map cleared");
  f.text("index", "01");
  f.text("intact", "k");
}

void sharedStrings() {
  Fixture f;
  f.eval(R"JS(
const list = []
const box = {}
const map = new Map()
let s = ""
for (let i = 0; i < 4; i++) { s += i; list.push(s); box["k" + i] = s; map.set(s, s); s += "," }
const lists = list.join("|")
const values = Object.values(box).join("|")
const keys = map.keys().join("|")
let error = null
s = "m"
s += "1"
try { throw new Error(s) } catch (e) { s += "2"; error = e.message }
const pass = v => v
s += "3"
const kept = pass(s)
s += "4"
let promised = ""
Promise.resolve(s).then(v => { promised = v })
s += "5"
const spread = [...[s], s]
s += "6"
const joined = spread.join("|")
s += s
)JS");
  f.runtime.drainJobs();
  f.text("lists", "0|0,1|0,1,2|0,1,2,3");
  f.text("values", "0|0,1|0,1,2|0,1,2,3");
  f.text("keys", "0|0,1|0,1,2|0,1,2,3");
  f.text("error", "m1");
  f.text("kept", "m123");
  f.text("promised", "m1234");
  f.text("joined", "m12345|m12345");
  f.text("s", "m123456m123456");
  const PocketInkJS::RootHandle held = f.runtime.retain(f.runtime.get("s"));
  f.eval("s += '!'; s += '!';");
  const PocketInkJS::StringView view =
      f.runtime.stringView(f.runtime.retained(held));
  require(view.size == 14, "retained string is unchanged");
}

void collectionThreshold() {
  PocketInkJS::Options options;
  options.maxGarbageBytes = 16U * 1024U;
  Fixture f(options, 128U * 1024U);
  f.eval("let held = []\nfunction small() { return {a: 1} }\n"
         "function large() { let t = 'x'; "
         "while (t.length < 20000) { t = t + t } return t.length }\n"
         "function churn() { for (let i = 0; i < 40; i++) { "
         "held = [i, {i}, 'n' + i] } }");
  const size_t before = f.runtime.memoryStats().heapUsedBytes;
  require(f.runtime.call("small", nullptr, 0).ok, "small call");
  require(f.runtime.memoryStats().heapUsedBytes > before, "small call defers GC");
  require(f.runtime.call("large", nullptr, 0).ok, "large call");
  require(f.runtime.memoryStats().heapUsedBytes <= before + 1024U,
          "large garbage is collected at once");
  for (int i = 0; i < 2000; i++)
    require(f.runtime.call("churn", nullptr, 0).ok, "churn");
  require(f.runtime.memoryStats().peakHeapUsedBytes < 100U * 1024U,
          "garbage stays bounded");

  // Holes behind the search position are still found when the tail is full.
  Fixture holes(PocketInkJS::Options{}, 52U * 1024U);
  holes.eval("let keep = []\nlet drop = []\n"
             "for (let i = 0; i < 150; i++) { keep.push({i}); "
             "drop.push('0123456789012345678901234567890123456789' + i) }");
  holes.eval("drop = null");
  holes.eval("const more = []\nfor (let i = 0; i < 150; i++) { "
             "more.push('0123456789012345678901234567890123456789' + i) }");
  require(holes.runtime.arrayLength(holes.runtime.get("more")) == 150,
          "freed blocks are reused");
}

void languageCompatibility() {
  Fixture f;
  f.eval(R"JS(
function factorial(n) {
  if (n <= 1) return 1
  return n * factorial(n - 1)
}
const recursive = factorial(6)
const missing = null
const optional = missing?.child?.value ?? 42
let optionalSideEffect = 0
missing?.(optionalSideEffect = 1)
let assigned = null
assigned ??= 9
const object = {first: 1, second: 2}
let keys = ""
for (const key in object) keys += key + ","
const template = `value=${assigned}, key=${object?.first}`
const set = new Set([1, 2, 2])
const setEntries = set.entries()
const arrayAlias = new Array(1, 2, 3)
const stringAlias = new String(123)
const numberAlias = new Number("12.5")
const booleanAlias = new Boolean(1)
const dateAlias = new Date(0)
const iso = dateAlias.toISOString()
)JS");
  require(f.number("recursive") == 720, "named recursion");
  require(f.number("optional") == 42, "optional chaining");
  require(f.number("optionalSideEffect") == 0,
          "optional call short circuit");
  require(f.number("assigned") == 9, "nullish assignment");
  f.text("keys", "first,second,");
  f.text("template", "value=9, key=1");
  require(f.runtime.arrayLength(f.runtime.get("setEntries")) == 2,
          "Set entries");
  require(f.runtime.arrayLength(f.runtime.get("arrayAlias")) == 3,
          "new Array alias");
  f.text("stringAlias", "123");
  require(std::fabs(f.number("numberAlias") - 12.5) < 0.0001,
          "new Number alias");
  require(f.boolean("booleanAlias"), "new Boolean alias");
  f.text("iso", "1970-01-01T00:00:00.000Z");
}

void tryLoopControl() {
  Fixture f;
  f.eval(R"JS(
let broke = ""
for (let i = 0; i < 3; i++) { try { if (i == 1) break; broke += i } catch (e) { broke += "C" } }
let continued = ""
for (let i = 0; i < 3; i++) { try { if (i == 1) continue; continued += i } catch (e) { continued += "C" } }
let caught = ""
for (let i = 0; i < 3; i++) { try { throw 1 } catch (e) { caught += i; break } }
let switched = ""
switch (1) { case 1: try { switched = "a"; break } catch (e) { switched = "C" } default: switched += "d" }
)JS");
  f.text("broke", "0");
  f.text("continued", "02");
  f.text("caught", "0");
  f.text("switched", "a");
  f.evalFails("try { continue } catch { throw 1 }", "continue outside a loop");
}

void appendAliasing() {
  Fixture f;
  f.eval(R"JS(
let s = "a"
let saved = ""
function grow() { s += "x"; return "y" }
function join(a, b) { return a + b }
function steal() { saved = s; s = ""; return "y" }
const binary = s + grow()
s = "a"
const call = join(s, grow())
s = "a"
const method = s.concat(grow())
s = "a"
const template = `${s}${grow()}`
s = "a"
s += grow()
const compound = s
s = "a"
s += steal()
const stolen = saved + "|" + s
const box = {text: "a"}
function growBox() { box.text += "x"; return "y" }
const property = box.text + growBox()
)JS");
  f.text("binary", "ay");
  f.text("call", "ay");
  f.text("method", "ay");
  f.text("template", "ay");
  f.text("compound", "ay");
  f.text("stolen", "a|ay");
  f.text("property", "ay");
  f.text("s", "ay");

  // More held strings than temporary roots must still be protected.
  PocketInkJS::Options options;
  options.maxTemporaryRoots = 2;
  Fixture full(options);
  full.eval(R"JS(
let t = "a"
function growT() { t += "x"; return "y" }
const packed = "1" + ("2" + ("3" + (t + growT())))
)JS");
  full.text("packed", "123ay");

  // Appending in place must not allocate a new string per step.
  Fixture loop(PocketInkJS::Options{}, 64U * 1024U);
  loop.eval("let log = ''\nfor (let i = 0; i < 1500; i++) { log += 'x'; }");
  require(loop.runtime.stringView(loop.runtime.get("log")).size == 1500,
          "append reuses its block");
}

void collectorOverflow() {
  PocketInkJS::Options options;
  options.maxGcWork = 4;
  Fixture f(options, 256U * 1024U);
  f.eval(R"JS(
const items = []
for (let i = 0; i < 300; i++) items.push({name: "item" + i, tags: [[i], {id: i}]})
function churn() { let t = ""; for (let i = 0; i < 50; i++) t = "garbage-" + i }
function intact() {
  for (let i = 0; i < 300; i++) {
    const it = items[i]
    if (it.name != "item" + i || it.tags[0][0] != i || it.tags[1].id != i) return false
  }
  return items.length == 300
}
)JS");
  const size_t before = f.runtime.memoryStats().heapUsedBytes;
  for (int i = 0; i < 1000; i++)
    require(f.runtime.callIfFunction("churn", nullptr, 0, nullptr).ok,
            "GC reclaims with a full mark stack");
  require(f.runtime.memoryStats().heapUsedBytes < before + 16U * 1024U,
          "GC keeps the heap bounded");
  const PocketInkJS::RunResult intact =
      f.runtime.callIfFunction("intact", nullptr, 0, nullptr);
  require(intact.ok && f.runtime.isTruthy(intact.value),
          "GC retains reachable values");
}

void recursionLimits() {
  PocketInkJS::Options options;
  options.maxCallDepth = 24;
  const char *source =
      "function f(n) { if (n > 0) { return 1 + f(n - 1) } return 0 }\n"
      "const deep = f(23)";
  Fixture f(options);
  f.eval(source);
  require(f.number("deep") == 23, "recursion reaches the call limit");
  f.evalFails("f(24)", "call limit");
  options.maxCallDepth = 200;
  options.maxNativeStackBytes = 64U * 1024U;
  Fixture bounded(options);
  bounded.eval("function f(n) { if (n > 0) { return 1 + f(n - 1) } return 0 }");
  bounded.evalFails("f(190)", "native stack limit");
  bounded.eval("const shallow = f(1)");
}

void shorthandAndIndexes() {
  Fixture f;
  f.eval("const o = {Math, JSON}\nconst kind = typeof o.Math\nlet a = [1]");
  f.text("kind", "object");
  f.evalFails("const p = {missingName}", "unknown shorthand");
  f.evalFails("a[4294967295] = 1", "array index limit");
  require(f.runtime.arrayLength(f.runtime.get("a")) == 1, "array unchanged");
}

void conversionsAndIteration() {
  Fixture f;
  f.eval(R"JS(
const parsed = [parseInt("0x1F"), parseInt("0b101"), parseInt("-0x10"), parseInt("0x1F", 16),
  parseInt("0b1", 16), parseInt("3000000000"), parseInt("08"), parseInt(" 12px"), parseInt("zz", 36),
  parseInt("0x"), parseInt("1", 1)].join()
const map = new Map([["a", 1], ["b", 2]])
let walked = ""
for (const [key, value] of map) walked += key + value
const kept = []
for (const entry of map) kept.push(entry)
let entry
for (entry of map) walked += entry[0]
walked += kept[0][0] + kept[1][1] + [...map].length + Array.from(map).length + Math.max(...map.values())
let caught = 0
for (const bad of [{}, null, 5]) { try { for (const x of bad) caught = 100 } catch (e) { if (e instanceof TypeError) caught++ } }
let first = 1, second = 2
first
++second
const newline = first * 10 + second
const large = [1e15, 9007199254740991, 1e21].join()
const dates = [new Date(5) - new Date(2), +new Date(7), new Date(1) < new Date(2)].join()
)JS");
  f.text("parsed", "31,5,-16,31,177,3000000000,8,12,1295,NaN,NaN");
  f.text("walked", "a1b2aba2222");
  require(f.number("caught") == 3, "for...of rejects non-iterables");
  require(f.number("newline") == 13, "increment after a newline");
  f.text("large", "1000000000000000,9007199254740991,1e+21");
  f.text("dates", "3,7,true");
}

// A Map loop that destructures reuses one pair: GC cannot run during a script,
// so a pair per step would exhaust this heap.
void mapIterationMemory() {
  Fixture f(PocketInkJS::Options{}, 64U * 1024U);
  f.eval("const map = new Map(); let sum = 0\n"
         "for (let i = 0; i < 100; i++) map.set(i, i)");
  f.eval("for (let i = 0; i < 40; i++)"
         "  for (const [key, value] of map) sum += value");
  require(f.number("sum") == 198000, "map loop result");
}

// Idioms taken from terser and esbuild output.
void minifiedCode() {
  Fixture f;
  f.eval(R"JS(
function list(t){for(var n="",e=0;e<t.length;e++){var r=t[e];n+=r}for(var e=0;e<2;e++)n+=".";return n}
function outer(){function t(t){return 2*t}return t(4)+t(5)}
const joined=list(["a","b"]),doubled=outer();
const made=[(new Map).size,new Map().size,typeof new Date,(new Error("q")).message,new Array(3).length].join();
const words={default:1,new:2,return:3,null:4,async:5,if(){return 6},async await(){}};
const {default:d,if:g}=words,named=d+words.new+words.return+words.null+words.async+g()+words?.new;
const missing=[null==0,null==void 0,0!=null,""==null].join();
let x=0,y=1,z=3;x||=5,y&&=6,z**=2;const some={};some.a||=7,some.a&&=8;const stored=[x,y,z,some.a].join();
const fraction=x?.5:1,chained=null?.[z++]?.(z++);
const nested=`a${`b${"}"}`}c${{k:"`"}.k}`,escaped=`\xE9\u{1F600}\u0041\``+"\xE9\u{1F600}\v\0".length;
)JS");
  f.text("joined", "ab..");
  require(f.number("doubled") == 18, "parameter shadows its function");
  f.text("made", "0,0,object,q,3");
  require(f.number("named") == 23, "keywords as property names");
  f.text("missing", "false,true,true,false");
  f.text("stored", "5,6,9,8");
  require(f.number("fraction") == 0.5 && f.number("z") == 9,
          "conditional fraction and optional calls");
  f.text("nested", "ab}c`");
  f.text("escaped", "\xC3\xA9\xF0\x9F\x98\x80"
                    "A`8");
  f.evalFails("const {return} = {}", "keyword as a binding");
  f.evalFails("`${`", "unterminated nested template");
}

void operatorPrecedence() {
  Fixture f;
  f.eval(R"JS(
const arithmetic = 2 + 3 * 4 ** 2 - 5
const shifts = 1 + 2 << 3 + 1
const comparison = 2 + 3 * 4 === 14 && 8 >> 1 === 4
const bitwise = 1 | 2 ^ 3 & 1
const rightPower = 2 ** 3 ** 2
const leftSubtract = 20 - 5 - 3
let skipped = 0
const shortAnd = false && (skipped = 1)
const shortOr = true || (skipped = 2)
const shortNullish = 7 ?? (skipped = 3)
const chosenNullish = null ?? 9
)JS");
  require(f.number("arithmetic") == 45, "arithmetic precedence");
  require(f.number("shifts") == 48, "shift precedence");
  require(f.boolean("comparison"), "comparison precedence");
  require(f.number("bitwise") == 3, "bitwise precedence");
  require(f.number("rightPower") == 512, "power associativity");
  require(f.number("leftSubtract") == 12, "subtraction associativity");
  require(f.number("skipped") == 0, "logical short circuit");
  require(f.number("shortNullish") == 7 && f.number("chosenNullish") == 9,
          "nullish behavior");
}

void standardMethods() {
  Fixture f;
  f.eval(R"JS(
const values = [10, 2, 30]
values.sort((a, b) => a - b)
const removed = values.splice(1, 1, 7, 8)
const last = values.at(-1)
const entries = values.entries()
const flat = [1, [2, [3]]].flat(2)
const flatMapped = [1, 2].flatMap(x => [x, x * 2])
const found = values.findIndex(x => x === 8)
const filled = [1, 2, 3].fill(9, 1)
const object = Object.assign({a: 1}, {b: 2})
const objectEntries = Object.entries(object)
const rebuilt = Object.fromEntries(objectEntries)
const hasB = Object.hasOwn(rebuilt, "b")
const replaced = "one two two".replace("two", "2")
const replacedAll = "one two two".replaceAll("two", "2")
const padded = "7".padStart(3, "0")
const repeated = "ab".repeat(3)
const stringAt = "abc".at(-1)
const fixed = (12.345).toFixed(2)
const hex = (255).toString(16)
const finite = Number.isFinite(12) && !Number.isFinite("12")
const json = JSON.stringify({when: new Date(0), promise: Promise.resolve(1)})
)JS");
  const PocketInkJS::Value values = f.runtime.get("values");
  require(f.runtime.arrayLength(values) == 4, "splice length");
  require(f.runtime.toNumber(f.runtime.arrayAt(values, 0)) == 2 &&
              f.runtime.toNumber(f.runtime.arrayAt(values, 1)) == 7 &&
              f.runtime.toNumber(f.runtime.arrayAt(values, 2)) == 8 &&
              f.runtime.toNumber(f.runtime.arrayAt(values, 3)) == 30,
          "sort and splice values");
  require(f.number("last") == 30 && f.number("found") == 2,
          "array at/findIndex");
  require(f.runtime.arrayLength(f.runtime.get("flat")) == 3,
          "array flat");
  require(f.runtime.arrayLength(f.runtime.get("flatMapped")) == 4,
          "array flatMap");
  require(f.boolean("hasB"), "Object helpers");
  f.text("replaced", "one 2 two");
  f.text("replacedAll", "one 2 2");
  f.text("padded", "007");
  f.text("repeated", "ababab");
  f.text("stringAt", "c");
  f.text("fixed", "12.35");
  f.text("hex", "ff");
  require(f.boolean("finite"), "Number helpers");
  f.text("json",
         "{\"when\":\"1970-01-01T00:00:00.000Z\",\"promise\":{}}");
}

void stringGrowthAndAliasing() {
  PocketInkJS::Options options;
  options.maxSteps = 2000000;
  Fixture f(options, 2U * 1024U * 1024U);
  f.eval(R"JS(
const chunk = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"
let grown = ""
function grow() {
  for (let i = 0; i < 4096; i += 1) {
    grown += chunk
    const observedLength = grown.length
  }
}
let original = "left"
let alias = original
original += "-right"
function pair(a, b) { return a + ":" + b }
let nestedSource = "x"
let nested = pair(nestedSource, nestedSource += "y")
let nestedLineSource = "x"
let nestedLine = pair(nestedLineSource, nestedLineSource += "y"
)
)JS");
  require(f.runtime.call("grow").ok, "large incremental string growth");
  require(f.runtime.stringView(f.runtime.get("grown")).size == 256U * 1024U,
          "incremental string length");
  f.text("alias", "left");
  f.text("original", "left-right");
  f.text("nested", "x:xy");
  f.text("nestedLine", "x:xy");
  const PocketInkJS::MemoryStats stats = f.runtime.memoryStats();
  require(stats.peakHeapUsedBytes < 1024U * 1024U,
          "newline-delimited incremental string peak memory");
}

void promisesAndAsync() {
  Fixture f;
  f.eval(R"JS(
let chained = 0
const direct = new Promise(resolve => resolve(4))
direct.then(value => { chained = value + 1 })
let awaited = 0
let caught = ""
let finalized = 0
async function compute() {
  const value = await Promise.resolve(10)
  return value + 2
}
compute().then(value => { awaited = value })
Promise.reject("bad").catch(error => { caught = error })
Promise.resolve(1).finally(() => { finalized = 1 })
)JS");
  for (int i = 0; i < 4; i++) {
    const PocketInkJS::RunResult drained = f.runtime.drainJobs();
    require(drained.ok, "Promise job drain");
  }
  require(f.number("chained") == 5, "Promise.then");
  require(f.number("awaited") == 12, "async/await");
  f.text("caught", "bad");
  require(f.number("finalized") == 1, "Promise.finally");
}

bool settleAwait(PocketInkJS::Runtime &runtime, PocketInkJS::Value promise, void *) {
  return runtime.settlePromise(promise, runtime.number(7), false);
}

void pendingAwaitAndLimits() {
  PocketInkJS::Options options;
  options.awaitPending = settleAwait;
  Fixture f(options);
  f.eval(R"JS(
let result = 0
async function pending() {
  const value = await new Promise(resolve => {})
  return value * 3
}
pending().then(value => { result = value })
)JS");
  f.runtime.drainJobs();
  require(f.number("result") == 21, "pending await host pump");

  Fixture errors;
  errors.evalFails("const fixed = 1\nfixed = 2", "const assignment accepted");
  errors.evalFails("while (true) {}", "execution limit accepted");

  Fixture callDepth;
  callDepth.eval("function dive(n) { return n > 0 ? dive(n - 1) : 0 }");
  const PocketInkJS::Value depthArgument = callDepth.runtime.number(100);
  require(!callDepth.runtime.call("dive", &depthArgument, 1).ok,
          "call depth limit accepted");
  require(std::strcmp(callDepth.runtime.error().message, "E093") == 0,
          "call depth reports E093");
}

PocketInkJS::Value noOpNative(PocketInkJS::Runtime &runtime, const PocketInkJS::Value *,
                         size_t, void *) {
  return runtime.undefined();
}

PocketInkJS::Value countingNative(PocketInkJS::Runtime &runtime, const PocketInkJS::Value *,
                             size_t, void *userData) {
  size_t *count = static_cast<size_t *>(userData);
  if (count != nullptr)
    (*count)++;
  return runtime.undefined();
}

PocketInkJS::Value rejectedFetch(PocketInkJS::Runtime &runtime, const PocketInkJS::Value *,
                            size_t, void *) {
  const PocketInkJS::Value promise = runtime.makePromise();
  runtime.settlePromise(promise, runtime.makeString("E190"), true);
  return promise;
}

PocketInkJS::Value pendingFilePicker(PocketInkJS::Runtime &runtime,
                                const PocketInkJS::Value *, size_t,
                                void *userData) {
  const PocketInkJS::Value promise = runtime.makePromise();
  if (userData != nullptr) {
    *static_cast<PocketInkJS::RootHandle *>(userData) = runtime.retain(promise);
  }
  return promise;
}

PocketInkJS::Value touchInsideButton(PocketInkJS::Runtime &runtime,
                                const PocketInkJS::Value *, size_t, void *) {
  return runtime.boolean(true);
}

void pendingPromiseFromEventCallback() {
  PocketInkJS::Options options;
  options.maxBindings = 192;
  options.maxNatives = 96;
  options.maxCallDepth = 24;
  options.maxSteps = 160000;
  Fixture fixture(options, 160U * 1024U);
  const char *firmwareBindings[] = {
      "console.log", "time.millis", "PocketInkJS.heapUsed", "PocketInkJS.heapFree",
      "PocketInkJS.heapPeak", "network.connected", "network.scan",
      "network.networks", "http.get", "fetch", "setTimeout",
      "setInterval", "clearTimeout", "clearInterval", "app.setWakeLock",
      "app.configGet", "app.configSet", "app.open",
      "fs.readFile", "fs.readFileSync", "fs.writeFile", "fs.writeFileSync",
      "fs.appendFile", "fs.appendFileSync", "fs.readdir",
      "fs.readdirSync", "fs.existsSync", "fs.stat", "fs.statSync",
      "fs.unlink", "fs.unlinkSync", "gpio.mode", "gpio.read", "gpio.write",
      "sensors.read", "audio.captureWav",
      "audio.capturePcm16", "audio.supports", "audio.load",
      "audio.loadBuffer", "audio.play", "audio.stop", "audio.update",
      "audio.release", "ui.setFont", "ui.fonts", "ui.setTextSize",
      "ui.setTextColor", "ui.setCursor", "ui.print", "ui.drawPixel",
      "ui.drawLine", "ui.drawRect", "ui.fillRect", "ui.fillScreen",
      "ui.imagePath", "ui.imageBuffer", "ui.vectorPath", "ui.vectorString",
      "ui.qr", "ui.button",
      "ui.listTouch", "ui.selectDraw", "ui.selectHit",
      "ui.getKeyboardInput", "ui.getDateInput",
  };
  for (const char *binding : firmwareBindings)
    require(fixture.runtime.bind(binding, noOpNative),
            "firmware-sized binding table");
  require(fixture.runtime.set("fs.promises.readFile",
                              fixture.runtime.get("fs.readFile")) &&
              fixture.runtime.set("fs.promises.writeFile",
                                  fixture.runtime.get("fs.writeFile")) &&
              fixture.runtime.set("fs.promises.appendFile",
                                  fixture.runtime.get("fs.appendFile")) &&
              fixture.runtime.set("fs.promises.readdir",
                                  fixture.runtime.get("fs.readdir")) &&
              fixture.runtime.set("fs.promises.stat",
                                  fixture.runtime.get("fs.stat")) &&
              fixture.runtime.set("fs.promises.unlink",
                                  fixture.runtime.get("fs.unlink")),
          "fs.promises aliases");
  PocketInkJS::RootHandle pickerPromise = PocketInkJS::kInvalidRoot;
  require(fixture.runtime.bind("files.pick", pendingFilePicker,
                               &pickerPromise),
          "file picker binding");
  require(fixture.runtime.bind("ui.buttonContains", touchInsideButton),
          "button hit-test binding");
  std::FILE *file = std::fopen("examples/pocketinkjs/ImageLab.js", "rb");
  require(file != nullptr, "ImageLab example missing");
  std::fseek(file, 0, SEEK_END);
  const long length = std::ftell(file);
  std::rewind(file);
  require(length >= 0, "ImageLab example length");
  std::vector<char> source(static_cast<size_t>(length) + 1U);
  require(std::fread(source.data(), 1, static_cast<size_t>(length), file) ==
              static_cast<size_t>(length),
          "ImageLab example read");
  std::fclose(file);
  source[static_cast<size_t>(length)] = '\0';
  fixture.eval(source.data());
  require(fixture.runtime.call("onStart").ok, "ImageLab onStart");
  require(fixture.runtime.call("onDraw").ok, "initial ImageLab draw");
  require(fixture.runtime.call("onUpdate").ok, "initial ImageLab update");

  const PocketInkJS::Value event = fixture.runtime.makeObject();
  require(fixture.runtime.objectSet(event, "type",
                                    fixture.runtime.makeString("down")) &&
              fixture.runtime.objectSet(event, "x", fixture.runtime.number(8)) &&
              fixture.runtime.objectSet(event, "y", fixture.runtime.number(152)),
          "touch event");
  bool called = false;
  const PocketInkJS::RunResult result =
      fixture.runtime.callIfFunction("onTouchDown", &event, 1, &called);
  require(result.ok, "pending Promise .then from event callback");
  require(called, "touch callback called");
  require(fixture.runtime.toBoolean(result.value), "touch callback result");
  require(fixture.boolean("picking"), "picker remains pending");
  require(fixture.runtime.call("onUpdate").ok,
          "app update while picker Promise is pending");
  require(fixture.runtime.call("onDraw").ok,
          "app draw while picker Promise is pending");
  for (int i = 0; i < 8; i++) {
    require(fixture.runtime.drainJobs().ok,
            "job drain while picker Promise is pending");
    require(fixture.boolean("picking"),
            "pending picker reaction did not run early");
    fixture.text("imagePath", "");
  }
  require(fixture.runtime.settlePromise(
              fixture.runtime.retained(pickerPromise),
              fixture.runtime.makeString("/images/test.png")),
          "picker settlement");
  fixture.runtime.release(pickerPromise);
  require(fixture.runtime.drainJobs().ok,
          "picker continuation from event callback");
  require(!fixture.boolean("picking"), "picker continuation completed");
  fixture.text("imagePath", "/images/test.png");
  require(fixture.runtime.call("onUpdate").ok,
          "app update after picker Promise settles");
  require(fixture.runtime.call("onDraw").ok,
          "app draw after picker Promise settles");

  pickerPromise = PocketInkJS::kInvalidRoot;
  called = false;
  const PocketInkJS::RunResult cancelTouch =
      fixture.runtime.callIfFunction("onTouchDown", &event, 1, &called);
  require(cancelTouch.ok && called,
          "second picker touch callback for cancellation");
  require(fixture.boolean("picking"),
          "picker remains pending before cancellation");
  require(fixture.runtime.settlePromise(fixture.runtime.retained(pickerPromise),
                                        fixture.runtime.boolean(false)),
          "picker cancellation settlement");
  fixture.runtime.release(pickerPromise);
  require(fixture.runtime.drainJobs().ok,
          "picker cancellation continuation from event callback");
  require(!fixture.boolean("picking"),
          "picker cancellation continuation completed");
  fixture.text("statusText", "Picker cancelled");
  fixture.text("imagePath", "/images/test.png");
  require(fixture.runtime.call("onUpdate").ok,
          "app update after picker cancellation");
  require(fixture.runtime.call("onDraw").ok,
          "app draw after picker cancellation");
}

void installHelloBindings(Fixture &fixture) {
  const char *bindings[] = {
      "console.log",       "setInterval",    "clearInterval",
      "network.connected", "ui.fillScreen",  "ui.setTextColor",
      "ui.setTextSize",    "ui.setCursor",   "ui.print",
      "ui.drawLine",       "ui.button",
  };
  for (const char *binding : bindings) {
    require(fixture.runtime.bind(binding, noOpNative), "example binding");
  }
  require(fixture.runtime.set("app.path",
                              fixture.runtime.makeString("/hello.js")) &&
              fixture.runtime.set("ui.WHITE", fixture.runtime.number(0)) &&
              fixture.runtime.set("ui.BLACK", fixture.runtime.number(1)),
          "example constants");
}

void installFetchBindings(Fixture &fixture) {
  require(fixture.runtime.bind("fetch", rejectedFetch), "fetch binding");
  const char *bindings[] = {"ui.fillScreen", "ui.setTextColor",
                            "ui.setCursor", "ui.print"};
  for (const char *binding : bindings) {
    require(fixture.runtime.bind(binding, noOpNative), "fetch UI binding");
  }
  require(fixture.runtime.set("ui.WHITE", fixture.runtime.number(0)) &&
              fixture.runtime.set("ui.BLACK", fixture.runtime.number(1)),
          "fetch constants");
}

void installSpikySnakeBindings(Fixture &fixture) {
  const char *bindings[] = {
      "console.log",    "setInterval",    "clearInterval",
      "app.setWakeLock", "ui.fillScreen", "ui.setTextColor",
      "ui.setTextSize", "ui.setCursor",   "ui.print",
      "ui.drawPixel",   "ui.drawLine",    "ui.drawRect",
      "ui.fillRect",
  };
  for (const char *binding : bindings) {
    require(fixture.runtime.bind(binding, noOpNative), "snake binding");
  }
  require(fixture.runtime.set("app.path",
                              fixture.runtime.makeString("/SpikySnake.js")) &&
              fixture.runtime.set("ui.WHITE", fixture.runtime.number(0)) &&
              fixture.runtime.set("ui.BLACK", fixture.runtime.number(1)),
          "snake constants");
}

void installPocketInkJSLimitsBindings(Fixture &fixture, size_t *logCount) {
  require(fixture.runtime.bind("console.log", countingNative, logCount),
          "limits logger binding");
  const char *bindings[] = {
      "setInterval",     "clearInterval", "app.setWakeLock",
      "PocketInkJS.heapUsed", "PocketInkJS.heapFree", "PocketInkJS.heapPeak",
      "ui.fillScreen",   "ui.setTextColor", "ui.setTextSize",
      "ui.setCursor",    "ui.print",      "ui.button",
      "ui.buttonContains",
  };
  for (const char *binding : bindings) {
    require(fixture.runtime.bind(binding, noOpNative), "limits binding");
  }
  require(fixture.runtime.set(
              "app.path", fixture.runtime.makeString("/PocketInkJSLimits.js")) &&
              fixture.runtime.set("ui.WHITE", fixture.runtime.number(0)) &&
              fixture.runtime.set("ui.BLACK", fixture.runtime.number(1)),
          "limits constants");
}

PocketInkJS::Value callChecked(Fixture &fixture, const char *name,
                          const PocketInkJS::Value *args, size_t argc,
                          const char *message) {
  const PocketInkJS::RunResult result = fixture.runtime.call(name, args, argc);
  if (!result.ok) {
    const PocketInkJS::Error &error = fixture.runtime.error();
    std::fprintf(stderr, "%s L%u:%u %s\n", name, error.line, error.column,
                 error.message);
    fail(message);
  }
  return result.value;
}

PocketInkJS::Value callChecked(Fixture &fixture, const char *name,
                          const char *message) {
  return callChecked(fixture, name, nullptr, 0, message);
}

void setMutableNumber(Fixture &fixture, const char *name, double value,
                      const char *message) {
  require(fixture.runtime.set(name, fixture.runtime.number(value), false),
          message);
}

void testSpikySnake(Fixture &fixture) {
  callChecked(fixture, "onStart", "snake onStart");
  callChecked(fixture, "onDraw", "snake onDraw");
  require(fixture.runtime.arrayLength(fixture.runtime.get("bodyX")) == 270 &&
              fixture.runtime.arrayLength(fixture.runtime.get("bodyY")) ==
                  270 &&
              fixture.runtime.arrayLength(fixture.runtime.get("cells")) ==
                  270,
          "snake body uses fixed grid-sized storage");

  // Hardware buttons turn relative to the current heading. A second turn in
  // the same movement tick is ignored so two quick presses cannot reverse it.
  require(fixture.number("direction") == fixture.number("DIR_RIGHT"),
          "snake initial direction");
  callChecked(fixture, "onMenu", "snake menu turn");
  require(fixture.number("nextDirection") == fixture.number("DIR_UP"),
          "snake menu turns left");
  callChecked(fixture, "onPower", "snake second turn");
  require(fixture.number("nextDirection") == fixture.number("DIR_UP"),
          "snake accepts one turn per tick");
  callChecked(fixture, "stepGame", "snake movement tick");
  require(fixture.number("direction") == fixture.number("DIR_UP"),
          "snake commits queued turn");
  callChecked(fixture, "onPower", "snake power turn");
  require(fixture.number("nextDirection") == fixture.number("DIR_RIGHT"),
          "snake power turns right");

  // Food grows at the head without advancing the tail.
  callChecked(fixture, "resetGame", "snake reset for food");
  const PocketInkJS::Value bodyX = fixture.runtime.get("bodyX");
  const PocketInkJS::Value bodyY = fixture.runtime.get("bodyY");
  const double foodTail = fixture.number("tailIndex");
  setMutableNumber(fixture, "foodX", 10, "snake food x setup");
  setMutableNumber(fixture, "foodY", 7, "snake food y setup");
  callChecked(fixture, "stepGame", "snake food tick");
  require(fixture.number("snakeLength") == 5 &&
              fixture.number("foodEaten") == 1 &&
              fixture.number("tailIndex") == foodTail,
          "snake food growth");

  PocketInkJS::Value foodArgs[3] = {fixture.runtime.get("foodX"),
                               fixture.runtime.get("foodY"),
                               fixture.runtime.boolean(false)};
  require(!fixture.runtime.toBoolean(callChecked(
              fixture, "isSpikeAt", foodArgs, 2, "snake food spike check")) &&
              !fixture.runtime.toBoolean(callChecked(
                  fixture, "isSnakeAt", foodArgs, 3,
                  "snake food occupancy check")),
          "snake places food only on an empty safe cell");

  // A spike removes an extra tail segment after ordinary movement.
  callChecked(fixture, "resetGame", "snake reset for spike");
  size_t head = static_cast<size_t>(fixture.number("headIndex"));
  require(fixture.runtime.arraySet(bodyX, head, fixture.runtime.number(13)) &&
              fixture.runtime.arraySet(bodyY, head,
                                       fixture.runtime.number(3)),
          "snake spike position setup");
  callChecked(fixture, "rebuildOccupancy",
              "snake spike occupancy setup");
  callChecked(fixture, "stepGame", "snake spike tick");
  require(fixture.number("snakeLength") == 3 &&
              fixture.number("spikeHits") == 1,
          "snake spike removes one tail segment");

  // The head is never removed when a one-segment snake crosses a spike.
  callChecked(fixture, "resetGame", "snake reset for minimum length");
  head = static_cast<size_t>(fixture.number("headIndex"));
  setMutableNumber(fixture, "tailIndex", static_cast<double>(head),
                   "snake minimum tail setup");
  setMutableNumber(fixture, "snakeLength", 1,
                   "snake minimum length setup");
  require(fixture.runtime.arraySet(bodyX, head, fixture.runtime.number(13)) &&
              fixture.runtime.arraySet(bodyY, head,
                                       fixture.runtime.number(3)),
          "snake minimum position setup");
  callChecked(fixture, "rebuildOccupancy",
              "snake minimum occupancy setup");
  callChecked(fixture, "stepGame", "snake minimum spike tick");
  require(fixture.number("snakeLength") == 1 &&
              fixture.number("spikeHits") == 0,
          "snake spike preserves head");

  auto prepareFourSegmentSnake = [&](bool collideWithBody) {
    callChecked(fixture, "resetGame", "snake reset for collision");
    setMutableNumber(fixture, "tailIndex", 0, "snake collision tail setup");
    setMutableNumber(fixture, "headIndex", 3, "snake collision head setup");
    setMutableNumber(fixture, "snakeLength", 4,
                     "snake collision length setup");
    setMutableNumber(fixture, "direction", fixture.number("DIR_RIGHT"),
                     "snake collision direction setup");
    setMutableNumber(fixture, "nextDirection", fixture.number("DIR_RIGHT"),
                     "snake collision next direction setup");
    const double x[] = {collideWithBody ? 7.0 : 6.0,
                        collideWithBody ? 6.0 : 7.0, 5, 5};
    const double y[] = {collideWithBody ? 6.0 : 5.0,
                        collideWithBody ? 5.0 : 6.0, 6, 5};
    for (size_t i = 0; i < 4; i++) {
      require(fixture.runtime.arraySet(bodyX, i, fixture.runtime.number(x[i])) &&
                  fixture.runtime.arraySet(bodyY, i,
                                           fixture.runtime.number(y[i])),
              "snake collision body setup");
    }
    setMutableNumber(fixture, "foodX", 10, "snake collision food x setup");
    setMutableNumber(fixture, "foodY", 10, "snake collision food y setup");
    callChecked(fixture, "rebuildOccupancy",
                "snake collision occupancy setup");
  };

  prepareFourSegmentSnake(false);
  callChecked(fixture, "stepGame", "snake departing tail tick");
  require(!fixture.boolean("gameOver"),
          "snake may enter the cell vacated by its tail");

  prepareFourSegmentSnake(true);
  callChecked(fixture, "stepGame", "snake body collision tick");
  require(fixture.boolean("gameOver"), "snake detects self collision");
  callChecked(fixture, "onDraw", "snake game-over draw");

  auto testWrap = [&](const char *directionName, double x, double y,
                      double expectedX, double expectedY,
                      const char *message) {
    callChecked(fixture, "resetGame", "snake reset for wrap");
    const size_t currentHead =
        static_cast<size_t>(fixture.number("headIndex"));
    setMutableNumber(fixture, "tailIndex", static_cast<double>(currentHead),
                     "snake wrap tail setup");
    setMutableNumber(fixture, "snakeLength", 1, "snake wrap length setup");
    require(fixture.runtime.arraySet(bodyX, currentHead,
                                     fixture.runtime.number(x)) &&
                fixture.runtime.arraySet(bodyY, currentHead,
                                         fixture.runtime.number(y)),
            "snake wrap position setup");
    setMutableNumber(fixture, "direction", fixture.number(directionName),
                     "snake wrap direction setup");
    setMutableNumber(fixture, "nextDirection", fixture.number(directionName),
                     "snake wrap next direction setup");
    setMutableNumber(fixture, "foodX", 7, "snake wrap food x setup");
    setMutableNumber(fixture, "foodY", 7, "snake wrap food y setup");
    callChecked(fixture, "rebuildOccupancy", "snake wrap occupancy setup");
    callChecked(fixture, "stepGame", message);
    const size_t nextHead =
        static_cast<size_t>(fixture.number("headIndex"));
    require(fixture.runtime.toNumber(fixture.runtime.arrayAt(bodyX, nextHead)) ==
                    expectedX &&
                fixture.runtime.toNumber(
                    fixture.runtime.arrayAt(bodyY, nextHead)) == expectedY,
            message);
  };
  testWrap("DIR_LEFT", 0, 4, 17, 4, "snake wraps left edge");
  testWrap("DIR_RIGHT", 17, 4, 0, 4, "snake wraps right edge");
  testWrap("DIR_UP", 4, 0, 4, 14, "snake wraps top edge");
  testWrap("DIR_DOWN", 4, 14, 4, 0, "snake wraps bottom edge");

  auto touch = [&](const char *callback, double x, double y,
                   const char *message) {
    PocketInkJS::Value event = fixture.runtime.makeObject();
    require(fixture.runtime.objectSet(event, "x", fixture.runtime.number(x)) &&
                fixture.runtime.objectSet(event, "y",
                                          fixture.runtime.number(y)),
            "snake touch event setup");
    return callChecked(fixture, callback, &event, 1, message);
  };

  callChecked(fixture, "resetGame", "snake reset for swipe");
  touch("onTouchDown", 100, 100, "snake swipe down event");
  // Swipes steer without asking for a redraw; the game timer draws the move.
  require(!fixture.runtime.toBoolean(
              touch("onTouchUp", 100, 60, "snake upward swipe")) &&
              fixture.number("nextDirection") == fixture.number("DIR_UP"),
          "snake swipe chooses dominant direction");

  callChecked(fixture, "resetGame", "snake reset for reverse swipe");
  touch("onTouchDown", 100, 100, "snake reverse swipe down event");
  require(!fixture.runtime.toBoolean(
              touch("onTouchUp", 60, 100, "snake reverse swipe")) &&
              fixture.number("nextDirection") == fixture.number("DIR_RIGHT"),
          "snake rejects swipe reversal");

  callChecked(fixture, "resetGame", "snake reset for short swipe");
  touch("onTouchDown", 100, 100, "snake short swipe down event");
  require(!fixture.runtime.toBoolean(
              touch("onTouchUp", 108, 108, "snake short swipe")) &&
              fixture.number("nextDirection") == fixture.number("DIR_RIGHT"),
          "snake ignores touch below swipe threshold");

  setMutableNumber(fixture, "gameOver", 1, "snake restart setup");
  require(fixture.runtime.toBoolean(
              callChecked(fixture, "onMenu", "snake button restart")) &&
              !fixture.boolean("gameOver") &&
              fixture.number("snakeLength") == 4,
          "snake button restarts after game over");

  // A completely occupied grid terminates food search cleanly instead of
  // looping or exceeding the interpreter step budget.
  setMutableNumber(fixture, "tailIndex", 0, "snake full-grid tail setup");
  setMutableNumber(fixture, "headIndex", 269, "snake full-grid head setup");
  setMutableNumber(fixture, "snakeLength", 270,
                   "snake full-grid length setup");
  for (size_t i = 0; i < 270; i++) {
    require(fixture.runtime.arraySet(bodyX, i,
                                     fixture.runtime.number(i % 18)) &&
                fixture.runtime.arraySet(bodyY, i,
                                         fixture.runtime.number(i / 18)),
            "snake full-grid body setup");
  }
  callChecked(fixture, "rebuildOccupancy",
              "snake full-grid occupancy setup");
  require(!fixture.runtime.toBoolean(
              callChecked(fixture, "placeFood", "snake full-grid food")) &&
              fixture.boolean("gameOver"),
          "snake handles a full board");

  callChecked(fixture, "onStop", "snake onStop");
}

void testPocketInkJSLimits(Fixture &fixture, size_t &logCount) {
  callChecked(fixture, "onStart", "limits onStart");
  callChecked(fixture, "onDraw", "limits onDraw");
  require(fixture.number("selected") == fixture.number("TEST_ARRAY") &&
              !fixture.boolean("active"),
          "limits initial state");

  callChecked(fixture, "onMenu", "limits select string");
  require(fixture.number("selected") == fixture.number("TEST_STRING"),
          "limits menu selection");

  auto start = [&](double test, const char *message) {
    setMutableNumber(fixture, "selected", test, message);
    callChecked(fixture, "startTest", message);
    require(fixture.boolean("active"), message);
  };
  auto stop = [&](const char *message) {
    callChecked(fixture, "stopTest", message);
    require(!fixture.boolean("active"), message);
  };

  start(fixture.number("TEST_ARRAY"), "limits start array");
  require(fixture.boolean("active"), "limits starts selected test");
  callChecked(fixture, "runBatch", "limits array batch");
  require(fixture.number("progress") == 256 &&
              fixture.runtime.arrayLength(fixture.runtime.get("arrayValue")) ==
                  256,
          "limits array growth batch");

  const size_t logsBeforeHeartbeat = logCount;
  setMutableNumber(fixture, "progress", 3840,
                   "limits array heartbeat setup");
  callChecked(fixture, "runBatch", "limits array heartbeat batch");
  require(logCount > logsBeforeHeartbeat,
          "limits array emits periodic heartbeat");
  stop("limits stop array");

  start(fixture.number("TEST_STRING"), "limits start string");
  callChecked(fixture, "runBatch", "limits string batch");
  require(fixture.number("progress") == 64 &&
              fixture.number("valueSize") == 4096,
          "limits string growth batch");
  size_t logsBeforeModeHeartbeat = logCount;
  setMutableNumber(fixture, "progress", 960,
                   "limits string heartbeat setup");
  callChecked(fixture, "runBatch", "limits string heartbeat batch");
  require(logCount > logsBeforeModeHeartbeat,
          "limits string emits periodic heartbeat");
  stop("limits stop string");

  start(fixture.number("TEST_OBJECT"), "limits start object");
  callChecked(fixture, "runBatch", "limits object batch");
  const PocketInkJS::Value object = fixture.runtime.get("objectValue");
  require(fixture.number("progress") == 128 &&
              fixture.runtime.toNumber(
                  fixture.runtime.objectGet(object, "p127")) == 127,
          "limits object property batch");
  logsBeforeModeHeartbeat = logCount;
  setMutableNumber(fixture, "progress", 896,
                   "limits object heartbeat setup");
  callChecked(fixture, "runBatch", "limits object heartbeat batch");
  require(logCount > logsBeforeModeHeartbeat,
          "limits object emits periodic heartbeat");
  stop("limits stop object");

  start(fixture.number("TEST_STACK"), "limits start stack");
  callChecked(fixture, "runBatch", "limits safe stack step");
  require(fixture.number("stackTarget") == 1 &&
              fixture.number("progress") == 1,
          "limits incremental stack probe");
  logsBeforeModeHeartbeat = logCount;
  callChecked(fixture, "runBatch", "limits stack heartbeat step");
  require(fixture.number("stackTarget") == 2 &&
              logCount > logsBeforeModeHeartbeat,
          "limits stack logs before recursive probe");
  stop("limits stop stack");

  start(fixture.number("TEST_FIBONACCI"), "limits start fibonacci");
  callChecked(fixture, "runBatch", "limits fibonacci step");
  callChecked(fixture, "runBatch", "limits second fibonacci step");
  require(fixture.number("fibonacciTarget") == 2 &&
              fixture.number("valueSize") == 1,
          "limits recursive fibonacci");
  stop("limits stop fibonacci");

  start(fixture.number("TEST_NESTED"), "limits start nested objects");
  callChecked(fixture, "runBatch", "limits nested object batch");
  require(fixture.number("progress") == 64 &&
              fixture.runtime.typeOf(fixture.runtime.get("nestedValue")) ==
                  PocketInkJS::ValueType::Object,
          "limits nested object growth");
  stop("limits stop nested objects");

  start(fixture.number("TEST_MAX_INT"), "limits start max integer");
  callChecked(fixture, "runBatch", "limits max integer test");
  fixture.text("resultText", "MAX SAFE 9007199254740991");
  require(!fixture.boolean("active") && fixture.number("progress") == 10,
          "limits integer precision test");

  start(fixture.number("TEST_MIXED"), "limits start mixed array");
  callChecked(fixture, "runBatch", "limits mixed array batch");
  require(fixture.runtime.arrayLength(fixture.runtime.get("arrayValue")) == 64,
          "limits multi-type array growth");
  stop("limits stop mixed array");

  start(fixture.number("TEST_PROMISES"), "limits start promises");
  for (size_t batch = 0; batch < 256; batch++) {
    callChecked(fixture, "runBatch", "limits promise batch");
    require(fixture.runtime.drainJobs(32).ok, "limits promise jobs");
  }
  require(fixture.number("promiseDone") == 1024 &&
              fixture.number("promiseRejectedCount") == 1024 &&
              fixture.number("promiseFinalized") == 1024,
          "limits sustained Promise chains, rejection, and finally");
  require(fixture.runtime.memoryStats().heapUsedBytes < 128U * 1024U,
          "settled Promise jobs are reclaimed");
  stop("limits stop promises");

  start(fixture.number("TEST_FUNCTIONS"), "limits start functions");
  callChecked(fixture, "runBatch", "limits function styles");
  fixture.text("resultText", "4 CALL STYLES = 36");

  start(fixture.number("TEST_ASYNC_SYNC"), "limits start async sync");
  for (size_t batch = 0; batch < 256; batch++) {
    callChecked(fixture, "runBatch", "limits async sync batch");
    require(fixture.runtime.drainJobs(32).ok, "limits async jobs");
  }
  require(fixture.number("asyncDone") == 65792,
          "limits sustained async and sync composition");
  require(fixture.runtime.memoryStats().heapUsedBytes < 128U * 1024U,
          "settled async jobs are reclaimed");
  stop("limits stop async sync");

  start(fixture.number("TEST_MATMUL"), "limits start matmul");
  callChecked(fixture, "runBatch", "limits matrix batch");
  require(fixture.number("progress") == 8 &&
              std::isfinite(fixture.number("valueSize")),
          "limits float matrix multiplication");
  stop("limits stop matmul");

  start(fixture.number("TEST_CONDITIONS"), "limits start conditions");
  callChecked(fixture, "runBatch", "limits condition wall");
  fixture.text("resultText", "32 CONDITIONS PASS");

  start(fixture.number("TEST_BITWISE"), "limits start bitwise");
  callChecked(fixture, "runBatch", "limits bitwise batch");
  require(fixture.number("progress") == 512,
          "limits bitwise state transitions");
  stop("limits stop bitwise");

  start(fixture.number("TEST_NULL_NEGATIVE"), "limits start null negative");
  callChecked(fixture, "runBatch", "limits null negative test");
  fixture.text("resultText", "NULL/NEGATIVE PASS");

  start(fixture.number("TEST_DATE_SET"), "limits start date set");
  callChecked(fixture, "runBatch", "limits date set batch");
  require(fixture.runtime.arrayLength(fixture.runtime.get("dateArray")) == 32 &&
              fixture.number("valueSize") > 32,
          "limits Date array and Set merging");
  stop("limits stop date set");

  start(fixture.number("TEST_GC_CYCLES"), "limits start cyclic GC");
  for (size_t batch = 0; batch < 64; batch++)
    callChecked(fixture, "runBatch", "limits cyclic GC batch");
  require(fixture.number("progress") == 2048 &&
              fixture.runtime.memoryStats().heapUsedBytes < 128U * 1024U,
          "limits cyclic garbage is reclaimed");
  stop("limits stop cyclic GC");

  start(fixture.number("TEST_STRING_ALIAS"), "limits start string alias");
  callChecked(fixture, "runBatch", "limits string alias test");
  fixture.text("resultText", "ALIAS IMMUTABLE PASS");

  start(fixture.number("TEST_JSON_CHURN"), "limits start JSON churn");
  for (size_t batch = 0; batch < 32; batch++)
    callChecked(fixture, "runBatch", "limits JSON churn batch");
  require(fixture.number("progress") == 256 &&
              fixture.runtime.memoryStats().heapUsedBytes < 128U * 1024U,
          "limits JSON roundtrips reclaim temporaries");
  stop("limits stop JSON churn");

  start(fixture.number("TEST_COLLECTIONS"), "limits start collections");
  callChecked(fixture, "runBatch", "limits collection methods");
  fixture.text("resultText", "COLLECTION METHODS PASS");

  setMutableNumber(fixture, "page", 4, "limits navigation page setup");
  const PocketInkJS::Value nextPage = fixture.runtime.number(1);
  const PocketInkJS::Value previousPage = fixture.runtime.number(-1);
  for (size_t press = 0; press < 100; press++) {
    callChecked(fixture, "changePage", &nextPage, 1,
                "limits repeated page advance");
    callChecked(fixture, "onDraw", "limits draw after page advance");
    callChecked(fixture, "changePage", &previousPage, 1,
                "limits repeated page reverse");
  }
  require(fixture.number("selected") == fixture.number("TEST_GC_CYCLES"),
          "limits repeated navigation remains responsive");

  callChecked(fixture, "onStop", "limits onStop");
}

void exampleScriptsParse() {
  const char *paths[] = {"examples/pocketinkjs/hello.js",
                         "examples/pocketinkjs/fetch.js",
                         "examples/pocketinkjs/SpikySnake.js",
                         "examples/pocketinkjs/PocketInkJSLimits.js"};
  for (const char *path : paths) {
    std::FILE *file = std::fopen(path, "rb");
    require(file != nullptr, "example file missing");
    std::fseek(file, 0, SEEK_END);
    const long length = std::ftell(file);
    std::rewind(file);
    require(length >= 0, "example length");
    std::vector<char> source(static_cast<size_t>(length) + 1U);
    require(std::fread(source.data(), 1, static_cast<size_t>(length), file) ==
                static_cast<size_t>(length),
            "example read");
    std::fclose(file);
    source[static_cast<size_t>(length)] = '\0';
    Fixture fixture;
    size_t logCount = 0;
    if (std::strcmp(path, "examples/pocketinkjs/hello.js") == 0) {
      installHelloBindings(fixture);
    } else if (std::strcmp(path, "examples/pocketinkjs/fetch.js") == 0) {
      installFetchBindings(fixture);
    } else if (std::strcmp(path, "examples/pocketinkjs/SpikySnake.js") == 0) {
      installSpikySnakeBindings(fixture);
    } else {
      installPocketInkJSLimitsBindings(fixture, &logCount);
    }
    fixture.eval(source.data());
    if (std::strcmp(path, "examples/pocketinkjs/hello.js") == 0) {
      require(fixture.runtime.call("onStart").ok, "hello onStart");
      require(fixture.runtime.call("onDraw").ok, "hello onDraw");
      require(fixture.runtime.call("onStop").ok, "hello onStop");
    } else if (std::strcmp(path, "examples/pocketinkjs/fetch.js") == 0) {
      require(fixture.runtime.call("onStart").ok, "fetch onStart");
      for (uint8_t i = 0; i < 4; i++) {
        require(fixture.runtime.drainJobs().ok, "fetch jobs");
      }
      fixture.text("status", "error: E190");
      require(fixture.runtime.call("onDraw").ok, "fetch onDraw");
    } else if (std::strcmp(path, "examples/pocketinkjs/SpikySnake.js") == 0) {
      testSpikySnake(fixture);
    } else {
      testPocketInkJSLimits(fixture, logCount);
    }
  }
}

} // namespace

int main() {
  languageCompatibility();
  tryLoopControl();
  appendAliasing();
  collectorOverflow();
  recursionLimits();
  shorthandAndIndexes();
  jsonFidelity();
  chainedAwait();
  literalsAndArrayLength();
  skippedCode();
  enumeration();
  sharedStrings();
  collectionThreshold();
  conversionsAndIteration();
  mapIterationMemory();
  minifiedCode();
  operatorPrecedence();
  standardMethods();
  stringGrowthAndAliasing();
  promisesAndAsync();
  pendingAwaitAndLimits();
  pendingPromiseFromEventCallback();
  exampleScriptsParse();
  std::puts("PocketInkJS runtime tests passed");
  return 0;
}
