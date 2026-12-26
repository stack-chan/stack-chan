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
  const row = Math.floor(pad.height / 2)
  const damage = new Uint8Array(pad.width)
  const port = {
    x: pad.x,
    y: pad.y,
    invalidate(left = 0, top = 0, width = pad.width, height = pad.height) {
      if (top <= row && row < top + height) damage.fill(1, Math.max(0, left), left + width)
    },
  }
  function drawRow() {
    const pixels = new Array(pad.width)
    trail.onDraw({
      fillColor(color, left, top, width, height) {
        if (top <= row && row < top + height) pixels.fill(color, Math.max(0, left), left + width)
      },
    })
    return pixels
  }

  const start = 20
  const step = 8
  const lineY = pad.y + row
  trail.onTouchBegan(port, 0, pad.x + start, lineY - 32)
  trail.onTouchEnded(port, 0, pad.x + start, lineY - 32)
  const background = drawRow()

  trail.onTouchBegan(port, 0, pad.x + start, lineY)
  for (let i = 1; i < 32; i++) trail.onTouchMoved(port, 0, pad.x + start + step * i, lineY)
  const before = drawRow()
  assert(before[start] !== background[start], 'keep all 32 positions until the next move')

  damage.fill(0)
  const endX = pad.x + start + step * 32
  trail.onTouchMoved(port, 0, endX, lineY)
  const after = drawRow()
  equal(after[start], background[start], 'the 33rd position removes the oldest dot')
  assert(after[start + step] !== background[start + step], 'the second dot stays visible')
  assert(
    after.every((color, i) => color === before[i] || damage[i]),
    'repaint the dropped dot and both crosshairs',
  )

  trail.onTouchEnded(port, 0, endX, lineY)
  trail.onTouchBegan(port, 0, endX, lineY + 32)
  assert(
    drawRow().every((color, i) => color === background[i]),
    'a new press clears the previous trail',
  )
}

trace('@@STACKCHAN_TEST:PASS@@\n')
