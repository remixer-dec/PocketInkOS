// ImageLab.js — file picker, image transform, sensor snapshot demo.
// Copy to SD card and open from Files.  MENU cycles transforms, POWER reads sensor.

const IMG_X = 4
const IMG_Y = 2
const IMG_W = 192
const IMG_H = 140
const TX_2X = 2 * IMG_X + IMG_W - 1
const TY_2Y = 2 * IMG_Y + IMG_H - 1

const TRANSFORMS = [
  {name: "Normal",   matrix: null},
  {name: "Flip H",   matrix: [-1, 0, 0, 1, TX_2X, 0]},
  {name: "Flip V",   matrix: [1, 0, 0, -1, 0, TY_2Y]},
  {name: "Rot 90",   matrix: [0, -1, 1, 0, IMG_X - IMG_Y, IMG_X + IMG_Y + IMG_W - 1]},
  {name: "Rot 180",  matrix: [-1, 0, 0, -1, TX_2X, TY_2Y]},
  {name: "Zoom 2x",  matrix: [2, 0, 0, 2, -(IMG_X + IMG_W / 2), -(IMG_Y + IMG_H / 2)]},
]
const TRANSFORM_COUNT = TRANSFORMS.length

const VIEW_IMAGE = 0
const VIEW_SENSOR = 1
const BTN_Y = 148
const BTN_H = 24
const STATUS_Y = 180

let imagePath = ""
let picking = false

function pickImage() {
  if (picking) return
  picking = true
  files.pick("/", "png,jpg,jpeg,webp,wbmp").then(selected => {
    picking = false
    if (selected === false) {
      statusText = "Picker cancelled"
    } else {
      imagePath = selected
      transformIndex = 0
      view = VIEW_IMAGE
      const parts = imagePath.split("/")
      statusText = parts[parts.length - 1].slice(0, 22)
    }
    dirty = true
  })
}
let transformIndex = 0
let view = VIEW_IMAGE
let sensorData = null
let statusText = "Tap Pick to open an image"
let dirty = true

function sensorSnapshot() {
  sensorData = sensors.read(true)
  statusText = sensorData.temperatureValid
    ? `Temp ${sensorData.temperatureC.toFixed(1)}°C  Hum ${sensorData.humidityPct.toFixed(0)}%`
    : sensorData.cpuTemperatureValid
    ? `CPU ${sensorData.cpuTemperatureC.toFixed(1)}°C`
    : "No sensor data"
  dirty = true
}

function drawImage() {
  const tf = TRANSFORMS[transformIndex]
  const opts = {x: IMG_X, y: IMG_Y, width: IMG_W, height: IMG_H, scaleToFit: true}
  if (tf.matrix !== null) opts.matrix = tf.matrix
  ui.imagePath(imagePath, opts)
}

function drawSensor() {
  if (sensorData === null) {
    ui.setCursor(IMG_X + 4, IMG_Y + IMG_H / 2 - 6)
    ui.print("Tap Sensor to read")
    return
  }
  ui.setCursor(IMG_X + 4, IMG_Y + 20)
  ui.print("Environment")
  ui.setCursor(IMG_X + 4, IMG_Y + 42)
  if (sensorData.temperatureValid) {
    ui.print(`Temp:  ${sensorData.temperatureC.toFixed(1)} °C`)
    ui.setCursor(IMG_X + 4, IMG_Y + 62)
    ui.print(`Humidity: ${sensorData.humidityPct.toFixed(0)}%`)
  } else {
    ui.print("No ambient sensor")
  }
  ui.setCursor(IMG_X + 4, IMG_Y + 90)
  ui.print("CPU")
  ui.setCursor(IMG_X + 4, IMG_Y + 110)
  if (sensorData.cpuTemperatureValid) {
    ui.print(`Temp:  ${sensorData.cpuTemperatureC.toFixed(1)} °C`)
  } else {
    ui.print("No CPU temp sensor")
  }
}

function onDraw() {
  ui.fillScreen(ui.WHITE)
  ui.setTextColor(ui.BLACK)
  ui.drawRect(IMG_X - 1, IMG_Y - 1, IMG_W + 2, IMG_H + 2, ui.BLACK)
  if (imagePath.length > 0 && view === VIEW_IMAGE) {
    drawImage()
  } else if (imagePath.length > 0 && view === VIEW_SENSOR) {
    drawSensor()
  } else if (imagePath.length === 0) {
    ui.setCursor(IMG_X + 8, IMG_Y + IMG_H / 2 - 6)
    ui.print("No image loaded")
  }

  ui.setCursor(IMG_X, STATUS_Y)
  ui.print(`${TRANSFORMS[transformIndex].name}  |  ${statusText.slice(0, 26)}`)

  const selView = view
  ui.button(IMG_X, BTN_Y, 40, BTN_H, "Pick", false, 1)
  ui.button(IMG_X + 44, BTN_Y, 36, BTN_H, "<", false, 2)
  ui.button(IMG_X + 84, BTN_Y, 24, BTN_H, "R", false, 1)
  ui.button(IMG_X + 112, BTN_Y, 36, BTN_H, ">", false, 2)
  ui.button(IMG_X + 152, BTN_Y, 40, BTN_H, "Sensor", selView === VIEW_SENSOR, 1)

  ui.setCursor(IMG_X, BTN_Y + BTN_H + 4)
  ui.print(imagePath.length > 0
    ? `IMG  |  ${TRANSFORMS[transformIndex].name}  |  ${view === VIEW_IMAGE ? "View" : "Sensor"}`
    : "Tap Pick to open an image")
}

function onTouchDown(event) {
  if (ui.buttonContains(event.x, event.y, IMG_X, BTN_Y, 40, BTN_H)) {
    pickImage()
    dirty = true
    return true
  }
  if (ui.buttonContains(event.x, event.y, IMG_X + 44, BTN_Y, 36, BTN_H)) {
    if (imagePath.length > 0) {
      transformIndex = (transformIndex - 1 + TRANSFORM_COUNT) % TRANSFORM_COUNT
      dirty = true
    }
    return true
  }
  if (ui.buttonContains(event.x, event.y, IMG_X + 84, BTN_Y, 24, BTN_H)) {
    if (imagePath.length > 0) {
      transformIndex = 0
      dirty = true
    }
    return true
  }
  if (ui.buttonContains(event.x, event.y, IMG_X + 112, BTN_Y, 36, BTN_H)) {
    if (imagePath.length > 0) {
      transformIndex = (transformIndex + 1) % TRANSFORM_COUNT
      dirty = true
    }
    return true
  }
  if (ui.buttonContains(event.x, event.y, IMG_X + 152, BTN_Y, 40, BTN_H)) {
    if (imagePath.length > 0) {
      view = view === VIEW_IMAGE ? VIEW_SENSOR : VIEW_IMAGE
      if (view === VIEW_SENSOR && sensorData === null) sensorSnapshot()
      dirty = true
    }
    return true
  }
  return false
}

function onUpdate() {
  if (dirty) {
    dirty = false
    return true
  }
  return false
}

function onMenu() {
  if (imagePath.length === 0) return false
  transformIndex = (transformIndex + 1) % TRANSFORM_COUNT
  dirty = true
  return true
}

function onPower() {
  if (imagePath.length === 0) return false
  view = view === VIEW_IMAGE ? VIEW_SENSOR : VIEW_IMAGE
  if (view === VIEW_SENSOR && sensorData === null) sensorSnapshot()
  dirty = true
  return true
}

function onStart() {
  console.log("[ImageLab] ready", app.path)
}

function onStop() {
  console.log("[ImageLab] exit")
}
