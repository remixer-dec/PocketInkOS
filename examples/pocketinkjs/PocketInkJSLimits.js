// Interactive PocketInkJS stress lab. Copy to the SD card and open it from Files.
// MENU selects, POWER runs, and the on-screen arrows change pages.

const TEST_ARRAY = 0
const TEST_STRING = 1
const TEST_OBJECT = 2
const TEST_STACK = 3
const TEST_FIBONACCI = 4
const TEST_NESTED = 5
const TEST_MAX_INT = 6
const TEST_MIXED = 7
const TEST_PROMISES = 8
const TEST_FUNCTIONS = 9
const TEST_ASYNC_SYNC = 10
const TEST_MATMUL = 11
const TEST_CONDITIONS = 12
const TEST_BITWISE = 13
const TEST_NULL_NEGATIVE = 14
const TEST_DATE_SET = 15
const TEST_GC_CYCLES = 16
const TEST_STRING_ALIAS = 17
const TEST_JSON_CHURN = 18
const TEST_COLLECTIONS = 19
const TEST_COUNT = 20
const TESTS_PER_PAGE = 4
const PAGE_COUNT = TEST_COUNT / TESTS_PER_PAGE

const RUN_INTERVAL_MS = 20
const ARRAY_BATCH = 256
const STRING_BATCH = 64
const OBJECT_BATCH = 128
const NESTED_BATCH = 64
const MIXED_BATCH = 64
const BITWISE_BATCH = 512
const DATE_SET_BATCH = 32
const STRING_CHUNK = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"

const testNames = [
  "ARRAY GROW", "STRING GROW", "OBJECT GROW", "CALL STACK",
  "FIBONACCI", "NESTED OBJ", "MAX INTEGER", "MIXED ARRAY",
  "PROMISES", "FUNCTIONS", "ASYNC+SYNC", "FLOAT MATMUL",
  "CONDITIONS", "BITWISE", "NULL+NEG", "DATE+SET",
  "GC+CYCLES", "STRING ALIAS", "JSON CHURN", "COLLECTIONS",
]

let page = 0
let selected = TEST_ARRAY
let active = false
let status = "READY"
let resultText = "Choose a test"
let runner = 0
let progress = 0
let valueSize = 0
let stackTarget = 0
let fibonacciTarget = 0
let arrayValue = []
let stringValue = ""
let objectValue = {}
let nestedValue = null
let promiseDone = 0
let promiseRejectedCount = 0
let promiseFinalized = 0
let asyncDone = 0
let bitState = 324508639
let dateArray = []
let mergedSet = new Set()
let matrixA = []
let matrixB = []

function logProgress(unit) {
  console.log("[limits] test/iterations/unit/size/heap/free/peak",
              testNames[selected], progress, unit, valueSize,
              PocketInkJS.heapUsed(), PocketInkJS.heapFree(), PocketInkJS.heapPeak())
}

function resetPayload() {
  progress = 0
  valueSize = 0
  stackTarget = 0
  fibonacciTarget = 0
  arrayValue = []
  stringValue = ""
  objectValue = {}
  nestedValue = null
  promiseDone = 0
  promiseRejectedCount = 0
  promiseFinalized = 0
  asyncDone = 0
  bitState = 324508639
  dateArray = []
  mergedSet = new Set()
  matrixA = []
  matrixB = []
  resultText = "Running..."
}

function finishTest(text) {
  clearInterval(runner)
  runner = 0
  active = false
  status = "PASS"
  resultText = text
  app.setWakeLock(false)
  console.log("[limits] pass test/iterations/size/result", testNames[selected],
              progress, valueSize, resultText)
  return true
}

function recurse(depth) {
  if (depth <= 0) return 0
  return 1 + recurse(depth - 1)
}

function fibonacci(value) {
  if (value < 2) return value
  return fibonacci(value - 1) + fibonacci(value - 2)
}

function runArrayGrowth() {
  let dirty = false
  for (let i = 0; i < ARRAY_BATCH; i += 1) {
    arrayValue.push(progress)
    progress += 1
    valueSize = arrayValue.length
    if (progress % 4096 === 0) {
      logProgress("items")
      dirty = true
    }
  }
  return dirty
}

function runStringGrowth() {
  let dirty = false
  for (let i = 0; i < STRING_BATCH; i += 1) {
    stringValue += STRING_CHUNK
    progress += 1
    valueSize = stringValue.length
    if (progress % 1024 === 0) {
      logProgress("bytes")
      dirty = true
    }
  }
  return dirty
}

function runObjectGrowth() {
  let dirty = false
  for (let i = 0; i < OBJECT_BATCH; i += 1) {
    objectValue[`p${progress}`] = progress
    progress += 1
    valueSize = progress
    if (progress % 1024 === 0) {
      logProgress("props")
      dirty = true
    }
  }
  return dirty
}

function runStackGrowth() {
  stackTarget += 1
  progress = stackTarget
  valueSize = stackTarget
  // Log before recursion so the last UART line brackets a depth failure.
  logProgress("frames")
  recurse(stackTarget)
  return true
}

function runFibonacci() {
  fibonacciTarget += 1
  progress = fibonacciTarget
  console.log("[limits] fibonacci input", fibonacciTarget)
  valueSize = fibonacci(fibonacciTarget)
  resultText = `fib(${fibonacciTarget})=${valueSize}`
  logProgress("result")
  return true
}

function runNestedObjects() {
  let dirty = false
  for (let i = 0; i < NESTED_BATCH; i += 1) {
    nestedValue = {level: progress, negative: -progress, parent: nestedValue}
    progress += 1
    valueSize = progress
    if (progress % 512 === 0) {
      logProgress("levels")
      dirty = true
    }
  }
  return dirty
}

function runMaxInteger() {
  arrayValue = [
    -Number.MAX_SAFE_INTEGER,
    -4294967296,
    -2147483649,
    -2147483648,
    2147483647,
    4294967295,
    4294967296,
    Number.MAX_SAFE_INTEGER,
    Number.MAX_SAFE_INTEGER + 1,
    Infinity,
  ]
  const safeExact = arrayValue[7] === 9007199254740991
  const beyondRounds = arrayValue[8] === 9007199254740992
  const signedExact = arrayValue[3] === -2147483648 &&
                      arrayValue[4] === 2147483647
  progress = arrayValue.length
  valueSize = arrayValue.length
  return finishTest(safeExact && beyondRounds && signedExact
                    ? "MAX SAFE 9007199254740991"
                    : "INTEGER CHECK FAILED")
}

function runMixedArray() {
  let dirty = false
  for (let i = 0; i < MIXED_BATCH; i += 1) {
    const kind = progress % 10
    if (kind === 0) arrayValue.push(null)
    if (kind === 1) arrayValue.push(-progress)
    if (kind === 2) arrayValue.push(progress + 0.25)
    if (kind === 3) arrayValue.push(`s${progress}`)
    if (kind === 4) arrayValue.push({value: progress})
    if (kind === 5) arrayValue.push([progress, -progress])
    if (kind === 6) arrayValue.push(new Date(progress * 1000))
    if (kind === 7) arrayValue.push(new Set([progress, progress]))
    if (kind === 8) arrayValue.push(true)
    if (kind === 9) arrayValue.push(undefined)
    progress += 1
    valueSize = arrayValue.length
    if (progress % 1024 === 0) {
      logProgress("mixed")
      dirty = true
    }
  }
  return dirty
}

function promiseResolved(value) {
  promiseDone += value >= 0 ? 1 : 0
  valueSize = promiseDone + promiseRejectedCount + promiseFinalized
}

function promiseIncrement(value) {
  return value + 1
}

function promiseRejected(value) {
  promiseRejectedCount += value <= 0 ? 1 : 0
  valueSize = promiseDone + promiseRejectedCount + promiseFinalized
  return -value
}

function promiseFinished() {
  promiseFinalized += 1
  valueSize = promiseDone + promiseRejectedCount + promiseFinalized
}

function runPromises() {
  for (let i = 0; i < 4; i += 1) {
    Promise.resolve(progress).then(promiseIncrement).then(promiseResolved)
    Promise.reject(-progress).catch(promiseRejected).finally(promiseFinished)
    progress += 1
  }
  if (progress % 128 === 0) {
    logProgress("settled")
    return true
  }
  return false
}

function classicAdd(a, b) {
  return a + b
}
const arrowAdd = (a, b) => a + b
const blockArrowAdd = (a, b) => {
  return a + b
}
function returnFunction() {
  return classicAdd
}

function runFunctions() {
  const returned = returnFunction()
  const answer = classicAdd(1, 2) + arrowAdd(3, 4) +
                 blockArrowAdd(5, 6) + returned(7, 8)
  progress = 4
  valueSize = answer
  return finishTest(answer === 36 ? "4 CALL STYLES = 36"
                                  : "FUNCTION CHECK FAILED")
}

function syncAdd(a, b) {
  return a + b
}
async function asyncDouble(value) {
  return syncAdd(value, value)
}
function asyncResolved(value) {
  asyncDone += value
  valueSize = asyncDone
}

function runAsyncSync() {
  asyncDouble(progress + 1).then(asyncResolved)
  progress += 1
  if (progress % 64 === 0) {
    logProgress("sum")
    return true
  }
  return false
}

function initializeMatrices() {
  if (matrixA.length !== 0) return
  for (let i = 0; i < 16; i += 1) {
    matrixA.push(i * 0.125 - 0.75)
    matrixB.push((15 - i) * 0.0625 + 0.25)
  }
}

function multiplyMatrices() {
  const output = new Array(16).fill(0)
  for (let row = 0; row < 4; row += 1) {
    for (let column = 0; column < 4; column += 1) {
      let sum = 0
      for (let k = 0; k < 4; k += 1) {
        sum += matrixA[row * 4 + k] * matrixB[k * 4 + column]
      }
      output[row * 4 + column] = sum
    }
  }
  return output
}

function runMatMul() {
  initializeMatrices()
  for (let i = 0; i < 8; i += 1) {
    arrayValue = multiplyMatrices()
    progress += 1
  }
  valueSize = arrayValue.reduce((sum, value) => sum + value, 0)
  if (progress % 64 === 0) {
    logProgress("checksum")
    return true
  }
  return false
}

function conditionWall(x) {
  return x > 0 && x < 1000 && x !== 2 && x !== 3 && x !== 5 && x !== 7 &&
         x !== 11 && x !== 13 && x !== 17 && x !== 19 && x !== 23 &&
         x !== 29 && x !== 31 && x !== 37 && x !== 41 && x !== 43 &&
         x !== 47 && x !== 53 && x !== 59 && x !== 61 && x !== 67 &&
         x !== 71 && x !== 73 && x !== 79 && x !== 83 && x !== 89 &&
         x !== 97 && (x & 1) === 1 && (x | 0) === x && (x ^ 0) === x &&
         (x >> 1) > 0 && (x >>> 1) > 0
}

function runConditions() {
  const pass = conditionWall(101)
  const reject = conditionWall(97)
  progress = 32
  valueSize = pass && !reject ? 32 : 0
  return finishTest(pass && !reject ? "32 CONDITIONS PASS"
                                    : "CONDITION CHECK FAILED")
}

function runBitwise() {
  for (let i = 0; i < BITWISE_BATCH; i += 1) {
    bitState = bitState ^ (bitState << 13)
    bitState = bitState ^ (bitState >>> 17)
    bitState = bitState ^ (bitState << 5)
    bitState = (bitState | 0) ^ ((progress & 255) << 16)
    progress += 1
  }
  valueSize = bitState >>> 0
  if (progress % 8192 === 0) {
    logProgress("state")
    return true
  }
  return false
}

function runNullNegative() {
  const nan = 0 / 0
  const pass = (null ?? -7) === -7 && (-5 % 2) === -1 &&
               (-1 >> 1) === -1 && (-1 >>> 0) === 4294967295 &&
               Number.isNaN(nan) && !Number.isFinite(Infinity) &&
               Math.abs(-123.5) === 123.5
  arrayValue = [null, undefined, -0, -1, -2147483648, nan, -Infinity]
  progress = arrayValue.length
  valueSize = pass ? arrayValue.length : 0
  return finishTest(pass ? "NULL/NEGATIVE PASS" : "EDGE CHECK FAILED")
}

function runDateSet() {
  let dirty = false
  for (let i = 0; i < DATE_SET_BATCH; i += 1) {
    dateArray.push(new Date(progress * 86400000))
    const nextSet = new Set([progress, progress % 17, -progress])
    for (const value of nextSet) mergedSet.add(value)
    progress += 1
    valueSize = dateArray.length + mergedSet.size
    if (progress % 512 === 0) {
      logProgress("date+set")
      dirty = true
    }
  }
  return dirty
}

function runGcCycles() {
  for (let i = 0; i < 32; i += 1) {
    const objectCycle = {step: progress, payload: [progress, -progress]}
    const arrayCycle = [objectCycle, `cycle-${progress}`]
    objectCycle.self = objectCycle
    objectCycle.array = arrayCycle
    arrayCycle.push(arrayCycle)
    progress += 1
  }
  valueSize = PocketInkJS.heapUsed()
  if (progress % 512 === 0) {
    logProgress("transient")
    return true
  }
  return false
}

function runStringAlias() {
  let original = "pink"
  const alias = original
  original += "js"
  const firstPass = alias === "pink" && original === "pinkjs"
  const nested = [original, original += "-runtime"]
  const nestedPass = nested[0] === "pinkjs" &&
                     nested[1] === "pinkjs-runtime"
  progress = 2
  valueSize = original.length
  return finishTest(firstPass && nestedPass ? "ALIAS IMMUTABLE PASS"
                                            : "ALIAS MUTATED")
}

function runJsonChurn() {
  for (let i = 0; i < 8; i += 1) {
    const source = {
      id: progress,
      negative: -progress,
      text: `json-${progress}`,
      values: [null, true, progress + 0.5],
      nested: {even: (progress & 1) === 0},
    }
    const encoded = JSON.stringify(source)
    const decoded = JSON.parse(encoded)
    if (decoded.id !== progress || decoded.text !== `json-${progress}`) {
      return finishTest("JSON ROUNDTRIP FAILED")
    }
    valueSize = encoded.length
    progress += 1
  }
  if (progress % 128 === 0) {
    logProgress("roundtrips")
    return true
  }
  return false
}

function runCollections() {
  const source = [9, 1, 5, 3, 7, 2, 8, 4, 6]
  const mapped = source.map(value => value * 2)
  const filtered = mapped.filter(value => value % 4 === 0)
  filtered.sort((a, b) => a - b)
  const sum = filtered.reduce((total, value) => total + value, 0)
  const removed = filtered.splice(1, 2, 10, 12)
  const pass = sum === 40 && filtered.join(",") === "4,10,12,16" &&
               removed.join(",") === "8,12"
  progress = source.length + mapped.length + filtered.length + removed.length
  valueSize = sum
  return finishTest(pass ? "COLLECTION METHODS PASS"
                         : "COLLECTION METHODS FAILED")
}

function runBatch() {
  if (!active) return false
  if (selected === TEST_ARRAY) return runArrayGrowth()
  if (selected === TEST_STRING) return runStringGrowth()
  if (selected === TEST_OBJECT) return runObjectGrowth()
  if (selected === TEST_STACK) return runStackGrowth()
  if (selected === TEST_FIBONACCI) return runFibonacci()
  if (selected === TEST_NESTED) return runNestedObjects()
  if (selected === TEST_MAX_INT) return runMaxInteger()
  if (selected === TEST_MIXED) return runMixedArray()
  if (selected === TEST_PROMISES) return runPromises()
  if (selected === TEST_FUNCTIONS) return runFunctions()
  if (selected === TEST_ASYNC_SYNC) return runAsyncSync()
  if (selected === TEST_MATMUL) return runMatMul()
  if (selected === TEST_CONDITIONS) return runConditions()
  if (selected === TEST_BITWISE) return runBitwise()
  if (selected === TEST_NULL_NEGATIVE) return runNullNegative()
  if (selected === TEST_DATE_SET) return runDateSet()
  if (selected === TEST_GC_CYCLES) return runGcCycles()
  if (selected === TEST_STRING_ALIAS) return runStringAlias()
  if (selected === TEST_JSON_CHURN) return runJsonChurn()
  return runCollections()
}

function startTest() {
  if (active) return false
  resetPayload()
  active = true
  status = "RUNNING"
  app.setWakeLock(true)
  console.log("[limits] start test/interval", testNames[selected],
              RUN_INTERVAL_MS)
  runner = setInterval(runBatch, RUN_INTERVAL_MS)
  return true
}

function stopTest() {
  if (!active) return false
  clearInterval(runner)
  runner = 0
  active = false
  status = "STOPPED"
  resultText = "Stopped by user"
  app.setWakeLock(false)
  console.log("[limits] stop test/iterations/size", testNames[selected],
              progress, valueSize)
  return true
}

function toggleTest() {
  if (active) return stopTest()
  return startTest()
}

function selectTest(value) {
  if (active) return false
  selected = (value + TEST_COUNT) % TEST_COUNT
  page = Math.floor(selected / TESTS_PER_PAGE)
  status = "READY"
  resultText = "Choose START"
  console.log("[limits] selected", testNames[selected])
  return true
}

function changePage(delta) {
  if (active) return false
  page = (page + delta + PAGE_COUNT) % PAGE_COUNT
  return selectTest(page * TESTS_PER_PAGE)
}

function onStart() {
  console.log("[limits] ready", app.path)
}

function onStop() {
  if (active) stopTest()
  console.log("[limits] exit test/iterations/size", testNames[selected],
              progress, valueSize)
}

function onDraw() {
  ui.fillScreen(ui.WHITE)
  ui.setTextColor(ui.BLACK)
  ui.setTextSize(2)
  ui.setCursor(20, 18)
  ui.print("PocketInkJS LIMITS")
  ui.setTextSize(1)
  ui.setCursor(166, 16)
  ui.print(`${page + 1}/${PAGE_COUNT}`)

  const first = page * TESTS_PER_PAGE
  ui.button(8, 32, 88, 28, testNames[first], selected === first)
  ui.button(104, 32, 88, 28, testNames[first + 1], selected === first + 1)
  ui.button(8, 64, 88, 28, testNames[first + 2], selected === first + 2)
  ui.button(104, 64, 88, 28, testNames[first + 3], selected === first + 3)

  ui.setCursor(10, 108)
  ui.print(`${status}: ${testNames[selected]}`)
  ui.setCursor(10, 123)
  ui.print(`ITER ${progress}  SIZE ${valueSize}`)
  ui.setCursor(10, 138)
  ui.print(resultText.slice(0, 30))

  ui.button(8, 158, 38, 30, "<", false, 2)
  ui.button(54, 158, 92, 30, active ? "STOP" : "START", active)
  ui.button(154, 158, 38, 30, ">", false, 2)
  ui.setCursor(18, 199)
  ui.print("MENU select | POWER run")
}

function onTouchDown(event) {
  const first = page * TESTS_PER_PAGE
  if (ui.buttonContains(event.x, event.y, 8, 32, 88, 28)) {
    return selectTest(first)
  }
  if (ui.buttonContains(event.x, event.y, 104, 32, 88, 28)) {
    return selectTest(first + 1)
  }
  if (ui.buttonContains(event.x, event.y, 8, 64, 88, 28)) {
    return selectTest(first + 2)
  }
  if (ui.buttonContains(event.x, event.y, 104, 64, 88, 28)) {
    return selectTest(first + 3)
  }
  if (ui.buttonContains(event.x, event.y, 8, 158, 38, 30)) {
    return changePage(-1)
  }
  if (ui.buttonContains(event.x, event.y, 54, 158, 92, 30)) {
    return toggleTest()
  }
  if (ui.buttonContains(event.x, event.y, 154, 158, 38, 30)) {
    return changePage(1)
  }
  return false
}

function onMenu() {
  if (active) return false
  return selectTest(selected + 1)
}

function onPower() {
  return toggleTest()
}
