import definitions from 'miniapp'
import { Application, Container } from 'piu/MC'
import { assert, equal } from 'testing/assert'

equal(definitions.length, 4, 'one archive should register all four mini apps')
equal(definitions[0].id, 'sample.stackchan-jump', 'the first game should be Stack-chan JUMP')
equal(definitions[1].id, 'sample.stackchan-catch', 'the second game should be Stack-chan CATCH')
equal(definitions[2].id, 'sample.ui-playground', 'the third mini app should be UI Playground')

const check = definitions.find((app) => app.id === 'sample.touch-check')
assert(check, 'the showcase must include Touch Check')
const context = { width: 300, height: 196, scope: { own() {} }, close() {} }
const root = check.create(context)
const viewport = new Container(null, {
  left: 10,
  top: 44,
  width: context.width,
  height: context.height,
  contents: [root],
})
new Application(null, { displayListLength: 4096, contents: [viewport] })

const pad = root.content('surface')
const readout = root.content('readout')
const phase = readout.content('phase')
const count = readout.content('count')
const touch = pad.behavior
equal(phase.string, 'READY', 'wait for the first contact')
equal(count.string, 'Count 0', 'start with no contacts')

const x = pad.x + 13
const y = pad.y + pad.height - 1
assert(root.hit(x, y) === pad, 'the readout must not block edge taps')
touch.onTouchBegan(pad, 0, x, y, 10)
equal(phase.string, 'DOWN', 'show a press')
equal(readout.content('x').string, `X ${x}`, 'show screen X even in an inset viewport')
equal(readout.content('y').string, `Y ${y}`, 'show screen Y including the AppBar')
assert(readout.y + readout.height <= y, 'uncover the bottom edge during the press')
touch.onTouchMoved(pad, 0, x, y, 11)
equal(phase.string, 'DOWN', 'a stationary hold remains a press')
for (let i = 1; i <= 100; i++) touch.onTouchMoved(pad, 0, x + i, y - i, 11 + i)
touch.onTouchMoved(pad, 0, x + 100, pad.y, 112)
equal(phase.string, 'MOVE', 'a long drag remains visible')
equal(readout.content('x').string, `X ${x + 100}`, 'keep the latest position')
assert(readout.y > pad.y, 'uncover the top edge during the drag')
touch.onTouchEnded(pad, 0, x + 101, pad.y, 113)
equal(readout.content('x').string, `X ${x + 101}`, 'record the release position even without a final move')
equal(phase.string, 'UP', 'keep the release visible')
equal(count.string, 'Count 1', 'moves and release do not add presses')
touch.onTouchBegan(pad, 0, x + 101, pad.y, 114)
equal(count.string, 'Count 2', 'a repeat at the same point counts again')
touch.onTouchCancelled(pad, 0)
equal(phase.string, 'CANCEL', 'distinguish cancellation from release')
const reopened = check.create(context)
equal(reopened.content('readout').content('count').string, 'Count 0', 'reopening starts a new check')

{
  const trail = reopened.content('surface').behavior
  const { width, height } = pad
  const damage = new Uint8Array(width * height)
  const palette = new Map()
  let frame

  function paint(target, value, x = 0, y = 0, w = width, h = height) {
    const left = Math.max(0, x)
    const right = Math.min(width, x + w)
    if (left >= right) return
    for (let row = Math.max(0, y); row < Math.min(height, y + h); row++) {
      target.fill(value, row * width + left, row * width + right)
    }
  }

  const port = {
    x: pad.x,
    y: pad.y,
    invalidate(...bounds) {
      paint(damage, 1, ...bounds)
    },
    fillColor(color, ...bounds) {
      if (!palette.has(color)) palette.set(color, palette.size + 1)
      paint(frame, palette.get(color), ...bounds)
    },
  }

  function render(message) {
    const previous = frame
    frame = new Uint8Array(width * height)
    trail.onDraw(port)
    if (previous) {
      assert(
        frame.every((color, i) => color === previous[i] || damage[i]),
        message,
      )
    }
    damage.fill(0)
    return frame
  }

  const row = Math.floor(height / 2)
  const start = 20
  const step = 7
  const first = row * width + start
  const lineY = pad.y + row
  const endX = pad.x + width - start
  const newY = lineY + 32
  trail.onTouchBegan(port, 0, endX, newY)
  const isolated = render()
  trail.onTouchEnded(port, 0, endX, newY)
  render('repaint the released marker')

  trail.onTouchBegan(port, 0, pad.x + start, lineY)
  for (let i = 1; i < 32; i++) trail.onTouchMoved(port, 0, pad.x + start + step * i, lineY)
  const before = render('redraw the trail and clear the previous marker')
  assert(before[first] !== isolated[first], 'keep all 32 positions until the next move')

  trail.onTouchMoved(port, 0, endX, lineY)
  const after = render('repaint the dropped dot and both crosshairs')
  equal(after[first], isolated[first], 'the 33rd position removes the oldest dot')
  assert(after[first + step] !== isolated[first + step], 'the second dot stays visible')

  trail.onTouchEnded(port, 0, endX, lineY)
  render('repaint the last marker after dragging')
  trail.onTouchBegan(port, 0, endX, newY)
  const reset = render('repaint the previous trail and the new marker')
  assert(
    reset.every((color, i) => color === isolated[i]),
    'a new press clears the previous trail',
  )
  trail.onTouchCancelled(port, 0)
  render('repaint the cancelled marker')
}

trace('@@STACKCHAN_TEST:PASS@@\n')
