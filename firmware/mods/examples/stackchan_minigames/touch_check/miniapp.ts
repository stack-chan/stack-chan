import type { MiniAppContext, MiniAppDefinition } from 'capabilities'
import 'piu/MC'
import type { Container as PiuContainer, Port as PiuPort } from 'piu/MC'

const BAR_HEIGHT = 36
const PHASE_WIDTH = 80
const COUNT_WIDTH = 104
const TRAIL_CAPACITY = 32
const INK = '#142c48'
const PAPER = '#f6faff'
const GRID = '#dce8f4'
const BLUE = '#1556bd'
const GREEN = '#06765d'
const ORANGE = '#a43e10'
const caption = new Style({ font: '16px Open Sans', color: INK, horizontal: 'center', vertical: 'middle' })
const valueStyle = new Style({ font: '16px Open Sans', color: '#ffffff', horizontal: 'center', vertical: 'middle' })
const barSkin = new Skin({ fill: INK })
const phaseSkin = new Skin({ fill: ['#435977', BLUE, GREEN, ORANGE] })

function drawTarget(port: PiuPort, x: number, y: number, color: string) {
  port.fillColor(color, x - 14, y - 1, 10, 3)
  port.fillColor(color, x + 5, y - 1, 10, 3)
  port.fillColor(color, x - 1, y - 14, 3, 10)
  port.fillColor(color, x - 1, y + 5, 3, 10)
  port.fillColor(color, x - 2, y - 2, 5, 5)
}

function valueLabel(name: string, width: number, text: string) {
  return new Label(null, { name, width, height: BAR_HEIGHT, style: valueStyle, string: text })
}

function createTouchCheck({ width, height }: MiniAppContext): PiuContainer {
  const axisWidth = Math.floor((width - PHASE_WIDTH - COUNT_WIDTH) / 2)
  const phase = valueLabel('phase', PHASE_WIDTH, 'READY')
  phase.skin = phaseSkin
  const xValue = valueLabel('x', axisWidth, 'X --')
  const yValue = valueLabel('y', axisWidth, 'Y --')
  const count = valueLabel('count', COUNT_WIDTH, 'Count 0')
  const readout = new Row(null, {
    name: 'readout',
    left: 0,
    top: height - BAR_HEIGHT,
    width,
    height: BAR_HEIGHT,
    skin: barSkin,
    contents: [phase, xValue, yValue, count],
  })

  class TouchCheckBehavior extends Behavior {
    #presses = 0
    #x = 0
    #y = 0
    #color = BLUE
    #trail = new Int16Array(TRAIL_CAPACITY * 2)
    #used = 0
    #next = 0

    onTouchBegan(port: PiuPort, _id: number, x: number, y: number) {
      count.string = `Count ${++this.#presses}`
      phase.string = 'DOWN'
      phase.state = 1
      this.#color = BLUE
      this.#used = 0
      this.#next = 0
      this.#record(port, x, y)
      port.invalidate()
    }

    onTouchMoved(port: PiuPort, _id: number, x: number, y: number) {
      if (this.#record(port, x, y) && phase.string !== 'MOVE') phase.string = 'MOVE'
    }

    onTouchEnded(port: PiuPort, _id: number, x: number, y: number) {
      this.#record(port, x, y)
      phase.string = 'UP'
      phase.state = 2
      this.#color = GREEN
      port.invalidate(this.#x - 14, this.#y - 14, 29, 29)
    }

    onTouchCancelled(port: PiuPort) {
      phase.string = 'CANCEL'
      phase.state = 3
      this.#color = ORANGE
      port.invalidate(this.#x - 14, this.#y - 14, 29, 29)
    }

    // Piu reports screen coordinates. Only the drawing uses local coordinates.
    #record(port: PiuPort, screenX: number, screenY: number) {
      const x = screenX - port.x
      const y = screenY - port.y
      if (this.#used && x === this.#x && y === this.#y) return false
      if (!this.#used || x !== this.#x) xValue.string = `X ${screenX}`
      if (!this.#used || y !== this.#y) yValue.string = `Y ${screenY}`

      if (y > height - BAR_HEIGHT - 20) readout.y = port.y
      else if (y < BAR_HEIGHT + 20) readout.y = port.y + height - BAR_HEIGHT

      if (this.#used) port.invalidate(this.#x - 14, this.#y - 14, 29, 29)
      if (this.#used === this.#trail.length) {
        port.invalidate(this.#trail[this.#next] - 2, this.#trail[this.#next + 1] - 2, 5, 5)
      } else this.#used += 2
      this.#x = x
      this.#y = y
      this.#trail[this.#next] = x
      this.#trail[this.#next + 1] = y
      this.#next = (this.#next + 2) % this.#trail.length
      port.invalidate(x - 14, y - 14, 29, 29)
      return true
    }

    onDraw(port: PiuPort) {
      port.fillColor(PAPER, 0, 0, width, height)
      for (let x = 0; x < width; x += 32) port.fillColor(GRID, x, 0, 1, height)
      for (let y = 0; y < height; y += 32) port.fillColor(GRID, 0, y, width, 1)
      if (!this.#used) {
        const middle = Math.floor((height - BAR_HEIGHT) / 2)
        drawTarget(port, Math.floor(width / 2), middle - 16, BLUE)
        port.drawStyle('Tap or drag', caption, 0, middle + 6, width, 26)
        return
      }
      for (let i = 0; i < this.#used; i += 2)
        port.fillColor('#659bf1', this.#trail[i] - 2, this.#trail[i + 1] - 2, 5, 5)
      drawTarget(port, this.#x, this.#y, this.#color)
    }
  }

  return new Container(null, {
    left: 0,
    top: 0,
    width,
    height,
    clip: true,
    contents: [
      new Port(null, { name: 'surface', left: 0, top: 0, width, height, active: true, Behavior: TouchCheckBehavior }),
      readout,
    ],
  })
}

const touchCheck: MiniAppDefinition = Object.freeze({
  id: 'sample.touch-check',
  title: 'Touch Check',
  create: createTouchCheck,
})

export default Object.freeze([touchCheck])
