// Minimal fetch/Promise example. Replace the URL with your endpoint.
let status = "loading"
let title = ""
let dirty = true

function onStart() {
  fetch("https://jsonplaceholder.typicode.com/todos/1")
    .then(response => response.json())
    .then(data => {
      title = data.title ?? "untitled"
      status = "loaded"
      dirty = true
    })
    .catch(error => {
      status = `error: ${error}`
      dirty = true
    })
}

function onDraw() {
  ui.fillScreen(ui.WHITE)
  ui.setTextColor(ui.BLACK)
  ui.setCursor(12, 28)
  ui.print(status)
  ui.setCursor(12, 48)
  ui.print(title)
}

function onUpdate() {
  const redraw = dirty
  dirty = false
  return redraw
}
