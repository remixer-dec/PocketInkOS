#include "sys/runtime/pocketinkjs/pocketinkjs.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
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

void closures() {
  Fixture f;
  f.eval(R"JS(
function counter() { let n = 0; return {inc: () => ++n, get() { return n }} }
const a = counter(), b = counter()
a.inc(); a.inc(); b.inc()
const separate = a.get() + "," + b.get()
const curry = x => y => z => x + y + z
const curried = curry(1)(2)(3)
const perPass = []
for (let i = 0; i < 3; i++) perPass.push(() => i)
const passes = perPass.map(g => g()).join()
const shared = []
for (var j = 0; j < 3; j++) shared.push(() => j)
const sharedVar = shared.map(g => g()).join()
function once() {
  function setup() { setup = () => "again"; return "first" }
  return setup() + " " + setup()
}
const redefined = once()
const memo = (g => { const seen = {}; return x => x in seen ? "hit" : (seen[x] = g(x)) })(x => x * 2)
const memoized = memo(4) + "," + memo(4)
let kept = []
function late() { return kept.map(g => g()).join() }
for (let i = 0; i < 3; i++) { const o = {i}; kept.push(() => o.i * 2) }
)JS");
  f.text("separate", "2,1");
  require(f.number("curried") == 6, "nested captures");
  f.text("passes", "0,1,2");
  f.text("sharedVar", "3,3,3");
  f.text("redefined", "first again");
  f.text("memoized", "8,hit");
  f.runtime.collectGarbage();
  const PocketInkJS::RunResult late = f.runtime.call("late");
  const PocketInkJS::StringView text = f.runtime.stringView(late.value);
  require(late.ok && text.size == 5 && std::memcmp(text.data, "0,2,4", 5) == 0,
          "captures survive a collection");
}

void hoisting() {
  Fixture f;
  f.eval(R"JS(
const early = twice(4)
function twice(x) { return x * factor }
var factor = 2
const beforeVar = typeof factor
function mutual(n) { return even(n); function even(n) { return n == 0 || odd(n - 1) } function odd(n) { return n != 0 && even(n - 1) } }
const isEven = mutual(10)
let dead = ""
function deadZone() { try { value } catch (e) { dead = e.name } let value = 1; return value }
const alive = deadZone()
function block(x) { if (x) { var inner = 5 } return inner }
const outlives = block(true) + "," + block(false)
)JS");
  require(std::isnan(f.number("early")), "function before its declaration");
  f.text("beforeVar", "number");
  require(f.boolean("isEven"), "functions refer to later ones");
  f.text("dead", "ReferenceError");
  require(f.number("alive") == 1, "variable works after its declaration");
  f.text("outlives", "5,undefined");
}

// `var` in a body without braces belongs to the function even if it never runs.
void hoistingFromSkippedBodies() {
  Fixture f;
  f.eval(R"JS(
let failures = ""
function test(name, run) { if (run() !== "outer") failures += name + " " }
test("if", () => { var w = "outer"; function f() { if (false) var w = 0; w = "inner" } f(); return w })
test("else", () => { var w = "outer"; function f() { if (true) {} else var w = 0; w = "inner" } f(); return w })
test("list", () => { var w = "outer"; function f() { if (false) var a = 1, w = 0; w = "inner" } f(); return w })
test("pattern", () => { var w = "outer"; function f() { if (false) var {w} = {}; w = "inner" } f(); return w })
test("if for", () => { var w = "outer"; function f() { if (false) for (var w = 0;;) {} w = "inner" } f(); return w })
test("if for in", () => { var w = "outer"; function f() { if (false) for (var w in {}) {} w = "inner" } f(); return w })
test("while", () => { var w = "outer"; function f() { while (false) var w = 0; w = "inner" } f(); return w })
test("for", () => { var w = "outer"; function f() { for (; false;) var w = 0; w = "inner" } f(); return w })
test("nested", () => { var w = "outer"; function f() { if (true) if (false) var w = 0; w = "inner" } f(); return w })
const argument = (function(e) { if (false) var e = 1; return e })("kept")
)JS");
  f.text("failures", "");
  f.text("argument", "kept");
}

void comparisonsWithNaN() {
  Fixture f;
  f.eval(R"JS(
const nan = [NaN < 1, NaN <= 1, NaN > 1, NaN >= 1, 1 <= NaN, NaN <= NaN, undefined >= 0, "x" <= 1].join()
const others = [1 <= 1, 2 >= 1, 1 < 2, "2" > 1, null >= 0, "a" <= "b", "b" >= "b", "10" < "9"].join()
)JS");
  f.text("nan", "false,false,false,false,false,false,false,false");
  f.text("others", "true,true,true,true,true,true,true,true");
}

void unshiftWithoutArguments() {
  Fixture f;
  f.eval(R"JS(
const list = []
const lengths = [list.unshift(), list.unshift.apply(list, []), list.unshift(1), list.unshift()].join()
)JS");
  f.text("lengths", "0,0,1,1");
}

void varReadsItselfInInitializer() {
  Fixture f;
  f.eval(R"JS(
var w = 9
function missing() { var a = a === undefined ? 100 : a; return a }
function shadowing() { var w = w === undefined ? 100 : w; return w }
function parameter(w) { var w = w === undefined ? 100 : w; return w }
function captured() { var w = w === undefined ? 100 : w; return () => w }
const results = [missing(), shadowing(), parameter(5), parameter(), captured()(), w].join()
)JS");
  f.text("results", "100,100,5,100,100,9");
}

void namesOutsideAscii() {
  Fixture f;
  f.eval(R"JS(
const o = {ɵa: 1}, é = 8
o.ɵb = 5
class Ä { #ö = 4; get() { return this.#ö } }
const half = () => { const q = é/2; return "a/b" + q }
const {ɵa} = o
const names = [ɵa, o["ɵb"], new Ä().get(), é/2/1, half()].join()
)JS");
  f.text("names", "1,5,4,4,a/b4");
}

void promiseFields() {
  PocketInkJS::Options options;
  options.maxSteps = 100000000;
  Fixture f(options);
  f.eval(R"JS(
const weak = new WeakMap(), promise = Promise.resolve(1)
weak.set(promise, "found")
promise.status = {text: "own"}
let sum = 0
for (let i = 0; i < 20000; i++) { const junk = {i, s: "x" + i}; sum += junk.i }
let settled = 0
promise.then(v => { settled = v })
)JS");
  f.runtime.collectGarbage();
  f.eval("const kept = weak.get(promise) + ' ' + promise.status.text");
  f.text("kept", "found own");
  require(f.runtime.drainJobs().ok, "promise jobs");
  require(f.number("settled") == 1, "a promise with fields still settles");
}

// Growing the last string in place must not leave an allocation cursor in it.
void stringGrowthMovesCursors() {
  const std::string script = R"JS(
let keep = [], bad = ""
for (let round = 0; round < 300; round++) {
  let junk = []
  for (let i = 0; i < 20; i++) junk.push({a: i, s: "k" + i + round})
  let s = "A" + round
  for (let i = 0; i < 400; i++) {
    s += "\u0001\u0002zz" + i
    if (i % 7 === 0) keep[(round * 13 + i) % 50] = {v: "v" + i}
  }
  keep[round % 50] = s
  junk = null
  for (let i = 0; i < 30; i++) { let t = {x: i, y: [i, "q" + i]}; if (t.y[0] !== i) bad = "corrupt" }
}
)JS";
  // Whether a cursor lands in the text depends on where the heap starts, which
  // the length of the source moves.
  for (size_t padding = 256; padding < 512; padding += 64) {
    PocketInkJS::Options options;
    options.maxSteps = 100000000;
    Fixture f(options);
    f.eval((std::string(padding, ' ') + script).c_str());
    f.text("bad", "");
  }
}

void prototypes() {
  Fixture f;
  f.eval(R"JS(
function Animal(name) { this.name = name }
Animal.prototype.speak = function() { return this.name + "!" }
function Dog(name) { Animal.call(this, name) }
Dog.prototype = Object.create(Animal.prototype)
Dog.prototype.constructor = Dog
const dog = new Dog("Rex")
const spoke = dog.speak() + (dog instanceof Animal) + (dog.constructor === Dog)
Dog.prototype.speak = function() { return "dog " + Animal.prototype.speak.call(this) }
const overridden = dog.speak()
delete Dog.prototype.speak
const revealed = dog.speak()
const ownKeys = Object.keys(dog).join() + JSON.stringify(dog)
const box = {v: 2, get double() { return this.v * 2 }, set double(x) { this.v = x / 2 }}
box.double = 10
const accessors = box.v + "," + box.double
function sum(...rest) { return this.base + rest.reduce((a, b) => a + b, 0) }
const bound = sum.bind({base: 1}, 2).bind({base: 9}, 3)(4) + "," + sum.apply({base: 5}, [1, 1])
Array.prototype.last = function() { return this[this.length - 1] }
const extended = [1, 2, 3].last() + "," + "last" in [] + Object.prototype.toString.call([])
const arrow = {v: 7, get() { return [1].map(() => this.v)[0] }}.get()
let loop = ""
try { const x = {}; Object.setPrototypeOf(x, Object.create(x)) } catch (e) { loop = e.name }
let nested = x => x
for (let i = 0; i < 500; i++) nested = nested.bind(null)
const deepBind = nested(3)
const map = new Map([["a", 1]])
map.note = "n"
const mapFields = map.note + map.size + [...map.keys()].join() + map.a
)JS");
  f.text("spoke", "Rex!truetrue");
  f.text("overridden", "dog Rex!");
  f.text("revealed", "Rex!");
  f.text("ownKeys", "name{\"name\":\"Rex\"}");
  f.text("accessors", "5,10");
  f.text("bound", "10,7");
  require(f.number("arrow") == 7, "arrow keeps this");
  f.text("loop", "TypeError");
  require(f.number("deepBind") == 3, "repeated bind does not nest");
  f.text("mapFields", "n1aundefined");
}

void classes() {
  Fixture f;
  f.eval(R"JS(
class Shape {
  static made = 0
  #secret = "s"
  sides = 0
  constructor(name) { this.name = name; Shape.made++ }
  get label() { return this.name + this.sides }
  secret() { return this.#secret }
  static create(...args) { return new this(...args) }
  toString() { return "<" + this.name + ">" }
}
class Square extends Shape {
  #secret = "q"
  sides = 4
  constructor(size) { super("square"); this.size = size }
  get label() { return super.label + "x" + this.size }
  own() { return this.#secret + super.secret() }
}
class Tiny extends Square {}
const tiny = Tiny.create(1)
const label = tiny.label + " " + tiny.own() + " " + tiny + " " + [tiny].join()
const chain = "" + (tiny instanceof Tiny) + (tiny instanceof Shape) + Tiny.made + tiny.constructor.name
const fields = JSON.stringify(tiny)
class HttpError extends Error { constructor(m, code) { super(m); this.name = "HttpError"; this.code = code } }
let caught = ""
try { throw new HttpError("gone", 410) } catch (e) { caught = e + e.code + (e instanceof HttpError) + (e instanceof Error) }
class Stack extends Array { peek() { return this[this.length - 1] } }
const stack = new Stack(); stack.push(1, 2)
const stacked = stack.peek() + "," + stack.length + Array.isArray(stack)
let errors = ""
const failing = [
  () => Shape(),
  () => { class A extends Shape { constructor() { this.x = 1 } } new A() },
  () => { class A extends Shape { constructor() {} } new A() },
  () => { class A extends 5 {} },
  () => new (() => 1)(),
  () => new Later() // Declared further down.
]
for (const g of failing) try { g(); errors += "-" } catch (e) { errors += e.name[0] }
const Mixed = (B => class extends B { extra = [1, 2].map(x => x * this.size) })(Square)
const mixed = new Mixed(3).extra.join()
class Later {}
)JS");
  f.text("label", "square4x1 qs <square> <square>");
  f.text("chain", "truetrue1Tiny");
  f.text("fields", "{\"sides\":4,\"name\":\"square\",\"size\":1}");
  f.text("caught", "HttpError: gone410truetrue");
  f.text("stacked", "2,2true");
  f.text("errors", "TRRTTR");
  f.text("mixed", "3,6");
}

// Everything an outer loop still needs must survive the collections that run
// between the passes of the loops inside it.
void collectionDuringLoops() {
  PocketInkJS::Options options;
  options.maxGarbageBytes = 0; // On every pass.
  options.maxSteps = 4000000;
  Fixture f(options, 96U * 1024U);
  f.eval(R"JS(
let total = 0, deleted = "", pairs = [], waited = ""
function busy(n) { for (let i = 0; i < n; i++) { const t = {i, list: [i]}; total += t.list[0] >= 0 ? 1 : 0 } }
function onUpdate() {
  for (let i = 0; i < 5000; i++) { const t = {i, list: [i, "text" + i]}; total += t.list.length > 0 ? 1 : 0 }
  const source = {a: {x: 1}, b: {x: 2}, c: {x: 3}}
  for (const k in source) {
    const v = source[k]
    delete source[k]
    for (let i = 0; i < 3; i++) { const t = [i, {v}]; deleted += t[1].v.x }
  }
  const map = new Map([["a", {q: 1}], ["b", {q: 2}]])
  for (const pair of map) {
    map.delete(pair[0])
    for (let i = 0; i < 3; i++) { const t = [i] }
    pairs.push(pair)
  }
  for (const [k, v] of new Map([["d", {q: 3}], ["e", {q: 4}], ["f", {q: 5}]])) {
    const made = []
    for (let i = 0; i < 4; i++) { const t = [i]; made.push([k + i]) }
    pairs.push(made[3][0] + v.q)
  }
  for (const s of [["a" + total], ["b" + total]].map(x => x[0]))
    for (let i = 0; i < 3; i++) { const t = [i]; if (i == 2) deleted += s[0] }
}
async function load() {
  for (let i = 0; i < 4; i++) { const t = {i}; waited += await Promise.resolve(t.i) }
  return {v: 5}
}
async function direct() {
  let made = []
  for (let i = 0; i < 6; i++) { const t = {i}; if (i > 2) made.push([i]) }
  return "made " + made.join()
}
function start() {
  load().then(o => { for (let i = 0; i < 4; i++) { const t = [i] } return o })
        .then(o => { for (let i = 0; i < 4; i++) { const t = [o] } waited += "+" + o.v })
}
)JS");
  require(f.runtime.call("onUpdate").ok, "allocation-heavy callback");
  require(f.number("total") == 5000, "every pass ran");
  require(f.runtime.memoryStats().peakHeapUsedBytes < 24U * 1024U,
          "garbage is collected during the callback");
  f.text("deleted", "111222333ab");
  f.eval("const pairText = JSON.stringify(pairs)");
  f.text("pairText", "[[\"a\",{\"q\":1}],[\"b\",{\"q\":2}],"
                     "\"d33\",\"e34\",\"f35\"]");
  require(f.runtime.call("start").ok && f.runtime.drainJobs(32).ok,
          "promise callbacks with loops");
  f.text("waited", "0123+5");
  const PocketInkJS::RunResult direct = f.runtime.call("direct");
  const PocketInkJS::StringView made =
      f.runtime.stringView(f.runtime.promiseResult(direct.value));
  require(direct.ok && made.size == 10 &&
              std::memcmp(made.data, "made 3,4,5", 10) == 0,
          "async callback keeps its own Promise");
}

void emptyCollectionsAndBudget() {
  PocketInkJS::Options options;
  options.maxSteps = 5000;
  Fixture f(options);
  f.eval("const lengths = [[].sort(), [].reverse(), [].splice(0, 1)]"
         ".map(a => a.length).join(); new Set().clear()");
  f.text("lengths", "0,0,0");
  // Used to hang: `accept(',')` succeeded without moving on.
  f.eval("function spin() { for (;;) {} }\n"
         "function comma() { return spin(), 1 }");
  require(!f.runtime.call("comma").ok, "endless loop before a comma ends");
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
  require(f.runtime.memoryStats().heapUsedBytes <
              before + options.maxGarbageBytes + 4U * 1024U,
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

void finallyAndCatch() {
  Fixture f;
  f.eval(R"JS(
let log = ""
function early() { try { return "a" } finally { log += "1" } }
function both() { try { throw 1 } catch (e) { return "c" + e } finally { log += "2" } }
function override() { try { throw 1 } finally { return "kept" } }
function loop() {
  let seen = ""
  for (let i = 0; i < 4; i++) {
    try { if (i == 1) continue; if (i == 3) break; seen += i } finally { seen += "f" }
  }
  return seen
}
function nested() {
  try { try { throw new TypeError("deep") } finally { log += "3" } }
  catch ({name, message}) { return name + message }
}
function held() {
  try { return ["r", 1].concat([2]) } finally { for (let i = 0; i < 2000; i++) { const junk = [i] } }
}
const results = [early(), both(), override(), loop(), nested()].join("|")
const word = {finally: 5}.finally
)JS");
  f.text("results", "a|c1|kept|0ff2ff|TypeErrordeep");
  f.text("log", "123");
  require(f.number("word") == 5, "finally as a property name");
  // The collector runs in loops of the outermost function, here in `finally`.
  const PocketInkJS::RunResult kept = f.runtime.call("held");
  require(kept.ok && f.runtime.arrayLength(kept.value) == 3,
          "return value survives a finally block");
  // An error passing through keeps the place where it was thrown.
  f.evalFails("try {\n  missing.x\n} finally { let a = 1 }", "rethrow");
  require(f.runtime.error().line == 2, "error line behind finally");
  f.evalFails("try { 1 }", "try alone");
}

void promiseBranches() {
  Fixture f;
  f.eval(R"JS(
let log = ""
const note = v => { log += v + " " }
let settle
const shared = new Promise(resolve => { settle = resolve })
shared.then(v => note("a" + v))
shared.then(v => note("b" + v)).then(() => note("b2"))
shared.finally(() => note("c"))
settle(1)
shared.then(v => note("d" + v))
const later = (value, ticks, bad) => new Promise((resolve, reject) => {
  let wait = Promise.resolve()
  for (let i = 0; i < ticks; i++) wait = wait.then(() => 0)
  wait.then(() => bad ? reject(value) : resolve(value))
})
let all, empty, race, settled, any, none, failed, wrong
Promise.all([later("x", 5), 2, later("y", 1)]).then(v => { all = v.join() })
Promise.all([]).then(v => { empty = "" + v.length })
Promise.all([later(1, 3), later("bad", 1, true)]).then(null, e => { failed = e })
Promise.all(5).catch(e => { wrong = e.name })
Promise.race([later("slow", 6), later("fast", 2)]).then(v => { race = v })
Promise.allSettled([later(1, 2), Promise.reject("no")]).then(v => { settled = JSON.stringify(v) })
Promise.any([later("q", 1, true), later("won", 4)]).then(v => { any = v })
Promise.any([Promise.reject(1), Promise.reject(2)]).catch(e => { none = e.name + e.errors })
)JS");
  // Collecting between the jobs must not lose any reaction.
  for (int i = 0; i < 200; i++) {
    require(f.runtime.drainJobs(1).ok, "promise jobs");
    f.runtime.collectGarbage();
  }
  f.text("log", "a1 b1 c d1 b2 ");
  f.text("all", "x,2,y");
  f.text("empty", "0");
  f.text("failed", "bad");
  f.text("wrong", "TypeError");
  f.text("race", "fast");
  f.text("settled", "[{\"status\":\"fulfilled\",\"value\":1},"
                    "{\"status\":\"rejected\",\"reason\":\"no\"}]");
  f.text("any", "won");
  f.text("none", "AggregateError1,2");
}

void typedArrays() {
  Fixture f;
  f.eval(R"JS(
const limits = [new Int8Array([128]), new Uint8ClampedArray([-5, 1.5, 300]), new Int16Array([32768]),
  new Uint16Array([-1]), new Int32Array([4294967295]), new Uint32Array([-1]), new Float32Array([0.25]),
  new Float64Array([0.1])].join("|")
const buffer = new ArrayBuffer(8)
const bytes = new Uint8Array(buffer)
const floats = new Float32Array(buffer)
floats[0] = 1
new Int16Array(buffer, 4, 1)[0] = -2
bytes.subarray(1, 3).subarray(1)[0] = 7
const shared = "" + bytes + (floats.buffer === buffer) + buffer.byteLength + floats.length
const copy = bytes.slice(4, 6)
copy[0] = 1
const separate = bytes[4]
const filled = "" + new Uint16Array(4).fill(258, 1, -1) + Int16Array.from([2, 4], x => x / 2)
const kinds = "" + (floats instanceof Float32Array) + (floats instanceof Uint8Array) + floats.constructor.name
let refused = 0
for (const make of [() => new Float32Array(new ArrayBuffer(5)), () => new Int16Array(buffer, 1),
  () => new Int16Array(buffer, 2, 4), () => new Float64Array(-1), () => bytes.set([1], 8)])
  try { make() } catch { refused++ }
let view = new Uint8Array([5, 6, 7]).subarray(1)
)JS");
  f.text("limits", "-128|0,2,255|-32768|65535|-1|4294967295|0.25|0.1");
  f.text("shared", "0,0,7,63,254,255,0,0true82");
  require(f.number("separate") == 254, "slice copies");
  f.text("filled", "0,258,258,01,2");
  f.text("kinds", "truefalseFloat32Array");
  require(f.number("refused") == 5, "typed array bounds");
  f.runtime.collectGarbage(); // The view alone keeps the elements.
  f.eval("const viewed = \"\" + view");
  f.text("viewed", "6,7");
}

void regexes() {
  Fixture f;
  f.eval(R"JS(
const parsed = /^\s*(\w+)\s*=\s*(["'])((?:\\.|[^\\])*?)\2(?!x)/.exec(' key = "a\\"b" ')
const found = [parsed[1], parsed[3], parsed.index, /b(x)?/.exec("ab")[1], /ж.€/i.test("ж😀€")].join()
const cut = "a1b22c".split(/\d+/).join() + "a1b".split(/(\d)/).length + "abc".split(/(?:)/).length + "a,b".split(",", 1)
const all = "a1b2".match(/\d/g).join("") + [..."a1b2".matchAll(/([a-z])\d/g)].map(m => m[1] + m.index).join("")
const swapped = "John Smith".replace(/(\w+) (\w+)/, "$2 $1 $$ $&") + "a-b".replace(/-(\w)/g, (m, c, at) => c.toUpperCase() + at)
const sticky = /b/y, global = /a/g
const state = "" + sticky.test("ab") + global.test("aa") + global.lastIndex + global.test("aa") + global.test("aa") + global.lastIndex
const made = new RegExp("[/]+", "gi")
const text = made.source + made.flags + (made instanceof RegExp) + "xay".search(/A/i) + /^b$/m.test("a\nb")
let bad = ""
for (const pattern of ["(", ")", "[a", "(?<n>a)"]) { try { new RegExp(pattern) } catch (e) { bad += e.name[0] } }
const six = 6
const divided = six / 2 / 1 + (six) / 3 / 1
if (six) /["'`(}]/.test("}") && (bad += "!")
const quoted = `${"a/b".replace(/[/`}]/, "}")}`
)JS");
  f.text("found", "key,a\\\"b,0,,true");
  f.text("cut", "a,b,c33a");
  f.text("all", "12a0b2");
  f.text("swapped", "Smith John $ John SmithaB1");
  f.text("state", "falsetrue1truefalse0");
  f.text("text", "[/]+gitrue1true");
  f.text("bad", "SSSS!");
  require(f.number("divided") == 5, "slashes still divide");
  f.text("quoted", "a}b");
  // A hopeless pattern runs out of steps, and long repeats out of memory.
  f.eval(R"JS(
const list = {a: 1}
function heads(o) { let seen = ""; for (var k in o.x = 5, list) seen += k; for (var q = 1, z = 2; q < 2; q++) seen += z; return seen }
function Failure(text) { this.message = text }
Failure.prototype = Object.create(Error.prototype)
Object.setPrototypeOf(Failure, Error)
const old = heads({}) + (Object.getPrototypeOf(Failure) === Error) + (new Failure("no") instanceof Error) + new Failure("no").message
const finite = "" + isFinite("12") + isFinite(1 / 0) + isFinite("x")
)JS");
  f.text("old", "a2truetrueno");
  f.text("finite", "truefalsefalse");
  f.evalFails("/(a+)+$/.test('a'.repeat(40) + 'b')", "endless backtracking");
  f.evalFails("/(?:a|b)*/.test('a'.repeat(20000))", "regex beyond the heap");
  f.eval("const after = /a/.test('a')");
  require(f.boolean("after"), "regex works after a failure");
}

void symbols() {
  Fixture f;
  f.eval(R"JS(
const a = Symbol("x"), b = Symbol("x"), bare = Symbol()
const o = {[a]: 1, plain: 2}
o[b] = 3
Object.defineProperty(o, Symbol.for("d"), {value: 4, enumerable: true})
let seen = ""
for (const k in o) seen += k
class Box { get [Symbol.toStringTag]() { return "Box" } static [a]() { return 7 } }
const m = new Map([[a, 1], [b, 2]])
const kinds = [typeof a, typeof bare, typeof Symbol, typeof Symbol.iterator, typeof "x", typeof ""].join()
const equal = [a === a, a === b, a == "x", Symbol.for("q") === Symbol.for("q"), Symbol("1") === Symbol.for("1"), Symbol.iterator === Symbol.iterator].join()
const stored = [o[a], o[b], o[Symbol.for("d")], a in o, bare in o, o.x === undefined, m.get(b), m.size].join()
const listed = [seen, Object.keys(o), Object.getOwnPropertyNames(o), JSON.stringify(o), JSON.stringify({a, l: [a]})].join()
const inClass = new Box()[Symbol.toStringTag] + Box[a]()
const missing = Symbol.observable === undefined
const cut = [["abcdef"], [1], [-3, 2], [1, 2], [2, -1], [9, 1], [1, NaN], [4, 9], [1, undefined]].slice(1).map(a => "abcdef".substr(...a)).join()
const asin = Math.asin(1) * 2 === Math.PI && isNaN(Math.asin(2))
)JS");
  f.text("kinds", "symbol,symbol,function,symbol,string,string");
  f.text("equal", "true,false,false,true,false,true");
  f.text("stored", "1,3,4,true,false,true,2,2");
  f.text("listed", "plain,plain,plain,{\"plain\":2},{\"l\":[null]}");
  f.text("inClass", "Box7");
  require(f.boolean("missing"), "unsupported symbols are undefined");
  f.text("cut", "bcdef,de,bc,,,,ef,bcdef");
  require(f.boolean("asin"), "Math.asin");
}

void proxiesAndReflect() {
  Fixture f;
  f.eval(R"JS(
let log = []
const flush = () => { const text = log.join(); log = []; return text }
const traps = {
  get(t, k, r) { log.push("get " + k); return Reflect.get(t, k, r) },
  set(t, k, v, r) { log.push("set " + k); return Reflect.set(t, k, v, r) },
  has(t, k) { log.push("has " + k); return k in t },
  deleteProperty(t, k) { log.push("del " + k); return delete t[k] },
  ownKeys(t) { log.push("keys"); return Reflect.ownKeys(t) }
}
const raw = {a: 1, get next() { return this.a + 1 }}, proxy = new Proxy(raw, traps)
proxy.a += 4
const read = [raw.a, proxy.next, "a" in proxy, Object.keys(proxy)].join()
const trapped = flush()
const removed = [delete proxy.a, raw.a, Object.keys(raw)].join()
const list = new Proxy([3, 1, 2], traps)
list.push(9)
list[0] = 4
const listed = [list.map(v => v * 2), list.length, Array.isArray(list), JSON.stringify(list), [...list.sort()]].join()
flush()
const child = Object.create(proxy)
child.own = 1
const inherited = [child.own, raw.own, flush()].join()
class Box { constructor(v) { this.v = v } }
const Made = new Proxy(Box, {construct: (t, args) => new t(args[0] + 1)})
const twice = new Proxy((a, b) => a + b, {apply: (t, self, args) => 2 * t(...args)})
const called = [new Made(1).v, new Made(1) instanceof Box, twice(1, 2), typeof twice].join()
const revocable = Proxy.revocable({a: 1}, {})
revocable.revoke()
let revoked = false
try { revocable.proxy.a } catch (error) { revoked = error instanceof TypeError }
const loop = {}
Object.setPrototypeOf(loop, new Proxy(loop, {}))
let endless = false
try { loop.missing } catch (error) { endless = true }
const reflected = [Reflect.get({get g() { return this.v }}, "g", {v: 8}), Reflect.apply(Math.max, null, [1, 5]),
  Reflect.construct(Box, [6]).v, Reflect.ownKeys({b: 1, [Symbol.for("s")]: 2}).length, Reflect.has({a: 1}, "b"), Reflect.isExtensible({})].join()
)JS");
  f.text("read", "5,6,true,a,next");
  f.text("trapped", "get a,set a,get next,get a,has a,keys");
  f.text("removed", "true,,next");
  f.text("listed", "8,2,4,18,4,true,[4,1,2,9],1,2,4,9");
  f.text("inherited", "1,,set own");
  f.text("called", "2,true,6,function");
  require(f.boolean("revoked"), "a revoked proxy throws");
  require(f.boolean("endless"), "a proxy in its own prototype chain throws");
  f.text("reflected", "8,5,6,2,false,true");
}

void iterators() {
  Fixture f;
  f.eval(R"JS(
class Range {
  constructor(n) { this.n = n }
  [Symbol.iterator]() { let i = 0; return {next: () => ({value: i, done: i++ >= this.n})} }
}
const range = new Range(4)
let sum = 0
for (const v of new Range(1e9)) { if (v > 3) break; sum += v }
const [first, , third, fourth, fifth = "none"] = range
const used = [sum, [...range], Math.max(...range), new Set(range).size, Array.from(range, v => v * v), first, third, fifth].join()
const keys = new Map([["a", 1], ["b", 2]]).keys()
const stepped = [keys.next().value, [...keys], [5].values().next().done, [].values().next().done, [..."ab"[Symbol.iterator]()]].join()
let refused = 0
for (const run of [() => [...{}], () => { for (const v of 5); }, () => { const [v] = {} }])
  try { run() } catch (error) { refused += error instanceof TypeError }
const mark = Symbol("m")
const own = [Object.getOwnPropertySymbols({[mark]: 1, k: 2})[0] === mark, Object.isExtensible({}), Object.isExtensible(1)].join()
)JS");
  f.text("used", "6,0,1,2,3,3,4,0,1,4,9,0,2,none");
  f.text("stepped", "a,b,false,true,a,b");
  require(f.number("refused") == 3, "values without an iterator are refused");
  f.text("own", "true,true,false");
}

void weakMapsReleaseKeys() {
  Fixture f;
  f.eval(R"JS(
const weak = new WeakMap(), seen = new WeakSet(), key = {}
weak.set(key, "kept")
seen.add(key)
function fill() { for (let i = 0; i < 50; i++) { const o = {}; weak.set(o, "value " + i + " of the weak map"); seen.add(o) } }
const kept = () => [weak.get(key), seen.has(key), weak.has({}), Object.keys(key).length].join()
let result
function check() { result = kept() }
)JS");
  const auto call = [&](const char *name) {
    require(f.runtime.callIfFunction(name, nullptr, 0, nullptr).ok, name);
  };
  call("fill");
  f.runtime.collectGarbage();
  const size_t before = f.runtime.memoryStats().heapUsedBytes;
  for (int i = 0; i < 20; i++)
    call("fill");
  f.runtime.collectGarbage();
  require(f.runtime.memoryStats().heapUsedBytes <= before + 256, "weak entries die with their keys");
  call("check");
  f.text("result", "kept,true,false,0");
}

void labelsAndPropertyWrites() {
  Fixture f;
  f.eval(R"JS(
let path = ""
outer: for (let i = 0; i < 4; i++) {
  for (const j of [0, 1, 2]) {
    if (j === 2) continue outer
    if (i === 2) break outer
    path += i + "" + j + " "
  }
}
block: { path += "in "; if (path) break block; path += "never" }
again: for (;;) switch (path.length) { case 99: continue again; default: break again }
let reads = 0
const counted = {get x() { reads++; return 1 }, set x(v) {}}
counted.x = 1
counted["x"] = 1
const afterWrites = reads
counted.x += 1
const array = [1, 2, 3]
for (const i in array) array[i] *= 2
const indexed = [afterWrites, reads, array, array["1"], "abc"["2"]].join()
)JS");
  f.text("path", "00 01 10 11 in ");
  f.text("indexed", "0,1,2,4,6,4,c");
  Fixture broken;
  broken.evalFails("[] = [] = (n) => n)", "a failing nested pattern ends");
}

void patternDefaultsAndTaggedTemplates() {
  Fixture f;
  f.eval(R"JS(
let runs = 0
const make = () => { runs++; return {z: runs} }
const inner = ({a: {z} = make()} = {}) => z
const nested = [inner(), inner({a: {z: 9}}), inner({}), runs].join()
function mixed(first = () => 7, {s: n = {}, p: i = []} = {}, [x, y] = [1, 2]) { return JSON.stringify([first(), n, i, x, y]) }
const parameters = mixed() + mixed(() => 1, {s: 1}, "ab")
const {a: {b, c: [d = 4, {e} = {e: 9}] = []} = {b: 1}} = {}
let g, h
[[g] = [6], {h} = {h: 7}] = [[5]]
let looped = ""
for (const [k, {v} = {v: "-"}] of [["a", {v: 1}], ["b"]]) looped += k + v
const taken = [b, d, e, g, h, looped].join()
let refused = false
try { (({a: {b}}) => b)({}) } catch (error) { refused = error instanceof TypeError }

const mark = Symbol("m"), at = "k"
const pick = ({[at + 1]: x = 5, [mark]: y, ...others}) => [x, y, Object.keys(others)].join()
const {[1]: second, ["len" + "gth"]: size} = [7, 8]
let assigned
;({[at]: assigned} = {k: 3})
const computed = [pick({k1: 1, [mark]: 2, z: 3}), pick({}), second, size, assigned].join()
const proto = Object.getPrototypeOf({}), has = (o, k) => Object.prototype.hasOwnProperty.call(o, k)
const builtIn = [has(proto, "constructor"), has(Array.prototype, "push"), has(proto, "push"), has({}, "constructor"), has([], "push")].join()
const source = {get twice() { return this.v * 2 }, v: 4, [mark]: "m"}
const copy = Object.create({p: 1}, Object.getOwnPropertyDescriptors(source))
copy.v = 5
const copied = [copy.twice, source.twice, copy.p, copy[mark], Object.keys(copy)].join()

const show = (strings, ...values) => JSON.stringify([strings, strings.raw, values])
const holder = {n: 3, tag(strings, value) { return this.n + strings[0] + value }}
const tagged = show`a${1}\n${{x: 2}}` + show`` + holder.tag`k${1}`
const raw = String.raw`(\d+)\n${1 + 1}\unicode`
const same = () => (strings => strings)`x${1}y`
const cached = same() === same() && same() !== (strings => strings)`x${1}y`
)JS");
  f.text("nested", "1,9,2,2");
  f.text("parameters", "[7,{},[],1,2][1,1,[],\"a\",\"b\"]");
  f.text("taken", "1,4,9,5,7,a1b-");
  require(f.boolean("refused"), "a missing nested value without a default");
  f.text("computed", "1,2,z,5,,,8,2,3");
  f.text("builtIn", "true,true,false,false,false");
  f.text("copied", "10,8,1,m,twice,v");
  f.text("tagged", R"([["a","\n",""],["a","\\n",""],[1,{"x":2}]][[""],[""],[]]3k1)");
  f.text("raw", "(\\d+)\\n2\\unicode");
  require(f.boolean("cached"), "a tagged template keeps its strings");
}

void objectKeysAndHelpers() {
  Fixture f;
  f.eval(R"JS(
const a = {}, b = {}
const map = new Map([[a, 1], [b, 2], ["text", 3]])
map.set(a, 4).set(Math.max, 5)
const found = [map.get(a), map.get(b), map.get({}), map.get("text"), map.get(Math.max), map.size].join()
const removed = "" + map.delete(b) + map.delete(b) + map.has(b) + ([...map.keys()][0] === a)
const hidden = new WeakMap()
class Point { constructor(x) { hidden.set(this, x) } get x() { return hidden.get(this) } }
const weak = "" + new Point(1).x + new Point(2).x + new WeakSet([a]).has(a) + new WeakSet([a]).has(b)
const called = "a-b-c".replaceAll("-", (match, at, text) => match + at + text.length) + "ab".replace("", () => "x")
const same = "" + Object.is(NaN, NaN) + Object.is(0, -0) + Object.is(a, a)
const frozen = Object.freeze(a) === a
const getter = Object.getOwnPropertyDescriptor({ get v() { return 1 } }, "v")
const item = Object.getOwnPropertyDescriptor([7], 0)
const described = typeof getter.get + item.value + item.enumerable + Object.getOwnPropertyDescriptor(a, "no")
let listed = ""
let bare
for (const key in listed += "k", {p: 1, q: 2}) listed += key
for (bare in listed += "-", {r: 1}) listed += bare
const rest = Math.log10(1000) + ["b", "c", "a"].sort((x, y) => x.localeCompare(y)).join("") + [null, 1, undefined].join()
const names = SyntaxError.name + ReferenceError.name
)JS");
  f.text("found", "4,2,,3,5,4");
  f.text("removed", "truefalsefalsetrue");
  f.text("weak", "12truefalse");
  f.text("called", "a-15b-35cxab");
  f.text("same", "truefalsetrue");
  require(f.boolean("frozen"), "Object.freeze returns its argument");
  f.text("described", "function7trueundefined");
  f.text("rest", "3abc,1,");
  f.text("listed", "kpq-r"); // Terser moves statements into the loop head.
  f.text("names", "SyntaxErrorReferenceError");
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
  require(fixture.runtime.retain(event) != PocketInkJS::kInvalidRoot,
          "touch event is kept for the second touch");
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
  closures();
  hoisting();
  hoistingFromSkippedBodies();
  comparisonsWithNaN();
  unshiftWithoutArguments();
  varReadsItselfInInitializer();
  namesOutsideAscii();
  promiseFields();
  stringGrowthMovesCursors();
  prototypes();
  classes();
  collectionDuringLoops();
  emptyCollectionsAndBudget();
  enumeration();
  sharedStrings();
  collectionThreshold();
  conversionsAndIteration();
  mapIterationMemory();
  minifiedCode();
  operatorPrecedence();
  standardMethods();
  finallyAndCatch();
  promiseBranches();
  typedArrays();
  symbols();
  proxiesAndReflect();
  iterators();
  weakMapsReleaseKeys();
  labelsAndPropertyWrites();
  patternDefaultsAndTaggedTemplates();
  objectKeysAndHelpers();
  regexes();
  stringGrowthAndAliasing();
  promisesAndAsync();
  pendingAwaitAndLimits();
  pendingPromiseFromEventCallback();
  exampleScriptsParse();
  std::puts("PocketInkJS runtime tests passed");
  return 0;
}
