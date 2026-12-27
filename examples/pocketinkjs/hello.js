// Copy this file to the SD card and open it from Files.
const PAGE_OVERVIEW = 0
const PAGE_TOUCH = 1
const PAGE_FETCH = 2
const NAV_Y = 168
const NAV_H = 28

let page = PAGE_OVERVIEW
let clock = new Date()
let clockTimer = 0
let touchCount = 0
let touchValue = 0
let pressedTouchButton = 0
let fetchStatus = "not loaded"
let fetchTitle = ""
let fetchRunning = false
let dirty = true

function refreshClock() {
  clock = new Date()
  dirty = true
  console.log("[hello] clock refreshed")
  return true
}

function loadExample() {
  if (fetchRunning) return
  fetchRunning = true
  fetchStatus = "loading..."
  fetchTitle = ""
  dirty = true

  fetch("https://jsonplaceholder.typicode.com/todos/1", {
    headers: {Accept: "application/json"},
    timeout: 8000,
    maxBytes: 2048,
  })
    .then(response => {
      fetchStatus = `${response.status} ${response.statusText}`
      return response.json()
    })
    .then(data => {
      fetchTitle = data.title ?? "untitled"
      fetchRunning = false
      dirty = true
    })
    .catch(error => {
      fetchStatus = `error: ${error}`
      fetchRunning = false
      dirty = true
    })
}

function onStart() {
  console.log("[hello] start", app.path)
  clockTimer = setInterval(refreshClock, 60000)
}

function onStop() {
  console.log("[hello] stop page/touches", page, touchCount)
  clearInterval(clockTimer)
}

function drawHeader(title) {
  ui.setTextSize(2)
  ui.setCursor(8, 18)
  ui.print(title)
  ui.drawLine(8, 24, 192, 24, ui.BLACK)
  ui.setTextSize(1)
}

function drawNavigation() {
  ui.button(2, NAV_Y, 62, NAV_H, "Info", page === PAGE_OVERVIEW)
  ui.button(69, NAV_Y, 62, NAV_H, "Touch", page === PAGE_TOUCH)
  ui.button(136, NAV_Y, 62, NAV_H, "Fetch", page === PAGE_FETCH)
}

function drawOverview() {
  drawHeader("PocketInkJS")
  ui.setCursor(10, 48)
  ui.print("Three small API demos")
  ui.setCursor(10, 70)
  ui.print(`Clock: ${clock.toISOString()}`)
  ui.setCursor(10, 92)
  ui.print(`Network: ${network.connected() ? "online" : "offline"}`)
  ui.setCursor(10, 114)
  ui.print(`Touches: ${touchCount}`)
  ui.setCursor(10, 136)
  ui.print("Choose a screen below.")
}

function drawTouch() {
  drawHeader("Touch buttons")
  ui.setCursor(10, 44)
  ui.print("Firmware component + hit test")
  ui.setTextSize(2)
  ui.setCursor(82, 78)
  ui.print(touchValue)
  ui.setTextSize(1)
  ui.button(16, 98, 76, 42, "-1", pressedTouchButton === -1, 2)
  ui.button(108, 98, 76, 42, "+1", pressedTouchButton === 1, 2)
  ui.setCursor(10, 158)
  ui.print(`${touchCount} touch events`)
}

function drawFetch() {
  drawHeader("Fetch")
  ui.setCursor(10, 46)
  ui.print(fetchStatus)
  ui.setCursor(10, 68)
  ui.print(fetchTitle.slice(0, 28))
  ui.setCursor(10, 82)
  ui.print(fetchTitle.slice(28, 56))
  ui.button(48, 112, 104, 36, fetchRunning ? "Loading" : "Load todo",
            fetchRunning)
}

function onDraw() {
  console.log("[hello] draw page", page)
  ui.fillScreen(ui.WHITE)
  ui.setTextColor(ui.BLACK)
  if (page === PAGE_OVERVIEW) drawOverview()
  if (page === PAGE_TOUCH) drawTouch()
  if (page === PAGE_FETCH) drawFetch()
  drawNavigation()
}

function navigationHit(x, y) {
  if (ui.buttonContains(x, y, 2, NAV_Y, 62, NAV_H)) return PAGE_OVERVIEW
  if (ui.buttonContains(x, y, 69, NAV_Y, 62, NAV_H)) return PAGE_TOUCH
  if (ui.buttonContains(x, y, 136, NAV_Y, 62, NAV_H)) return PAGE_FETCH
  return -1
}

function onTouchDown(event) {
  console.log("[hello] touch down x/y/page", event.x, event.y, page)
  touchCount += 1
  const nextPage = navigationHit(event.x, event.y)
  if (nextPage >= 0) {
    page = nextPage
    dirty = true
    return true
  }

  if (page === PAGE_TOUCH &&
      ui.buttonContains(event.x, event.y, 16, 98, 76, 42)) {
    touchValue -= 1
    pressedTouchButton = -1
    dirty = true
    return true
  }
  if (page === PAGE_TOUCH &&
      ui.buttonContains(event.x, event.y, 108, 98, 76, 42)) {
    touchValue += 1
    pressedTouchButton = 1
    dirty = true
    return true
  }
  if (page === PAGE_FETCH && !fetchRunning &&
      ui.buttonContains(event.x, event.y, 48, 112, 104, 36)) {
    loadExample()
    return true
  }
  return false
}

function onTouchUp() {
  if (pressedTouchButton === 0) return false
  console.log("[hello] touch up button", pressedTouchButton)
  pressedTouchButton = 0
  dirty = true
  return true
}

function onUpdate() {
  const redraw = dirty
  dirty = false
  if (redraw) console.log("[hello] update redraw page", page)
  return redraw
}

function onSave() {
  return JSON.stringify({page, touchCount, touchValue})
}
