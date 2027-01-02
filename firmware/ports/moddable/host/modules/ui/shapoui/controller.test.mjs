import assert from 'node:assert/strict'
import { test } from 'node:test'
import { MainView } from './controller.js'

function setup() {
  const events = []
  const record = (...args) => events.push(args)
  const binding = {
    reset() {
      record('reset')
    },
    regions(buffer, force) {
      record('regions', force)
      if (!force) return 0
      new Int16Array(buffer).set([0, 0, 320, 240])
      return 1
    },
    prepare() {
      record('prepare')
    },
    row(...args) {
      record('row', ...args)
    },
    add(...args) {
      return record('add', ...args)
    },
    hit() {
      return 3
    },
    close() {
      record('close')
    },
    band(buffer, x, y, w, h) {
      assert.ok(buffer.byteLength >= w * h * 2)
      record('band', x, y, w, h)
    },
  }
  const screen = {
    begin(...args) {
      record('begin', ...args)
    },
    send() {},
    end() {
      record('end')
    },
  }
  const eye = { open: 1, gazeX: 0, gazeY: 0 }
  const color = { r: 0, g: 0, b: 0 }
  const ui = new MainView(binding, screen, {
    eyes: { left: eye, right: eye },
    mouth: { open: 0 },
    theme: { primary: color, secondary: color },
  })
  function tap(x, y) {
    ui.onTouchBegan(0, x, y)
    ui.onTouchEnded(0, x, y)
  }
  return { ui, events, tap, screen }
}
test('replacement and stale close dispose each screen once', () => {
  const { ui, events } = setup()
  const stale = ui.setMain({ kind: 'container' }, () => events.push('a'))
  ui.setMain({ kind: 'label' }, { onClose: () => events.push('b') })
  stale()
  assert.equal(ui.isFaceForeground, false)
  ui.showFace()
  ui.showFace()
  ui.close()
  ui.close()
  assert.deepEqual(events, ['a', 'b', ['close']])
})
test('host binds before installing the drawer rows, then choice dispatches by value', () => {
  const { ui, tap, events } = setup()
  assert.ok(ui.bindDrawerAction('pick', (value) => events.push(value)))
  assert.equal(
    ui.bindDrawerAction('setMain', () => {}),
    false,
  )
  ui.setDrawerButtons([{ key: 'pick', kind: 'choice', label: 'Color', options: [{ label: 'Red', value: 'red' }] }])
  tap(300, 20)
  tap(182, 10)
  tap(182, 60)
  assert.deepEqual(events, ['red'])
  assert.equal(ui.drawer.opened, false)
})
test('mini-app scope closes on replacement and unregister is idempotent', () => {
  const { ui, events } = setup()
  const off = ui.miniApps.register({
    id: 'test',
    create({ scope }) {
      scope.own(() => events.push('disposed'))
      return { kind: 'container' }
    },
  })
  assert.ok(ui.launchMiniApp('test'))
  ui.showFace()
  off()
  off()
  assert.equal(ui.launchMiniApp('test'), false)
  assert.deepEqual(events, ['disposed'])
})
test('bands cover the requested area and transaction ends even on send failure', () => {
  const { ui, events, screen } = setup()
  ui.paint(1)
  assert.deepEqual(
    events.filter((e) => e[0] === 'band'),
    [
      ['band', 0, 0, 320, 16],
      ['band', 0, 16, 320, 16],
      ['band', 0, 32, 320, 12],
    ],
  )
  screen.send = () => {
    throw new Error('LCD')
  }
  assert.throws(() => ui.paint(), /LCD/)
  assert.deepEqual(events.at(-1), ['end'])
})
test('a keyed effect is replaced and a stale removal leaves the replacement mounted', () => {
  const { ui, events } = setup()
  const old = { kind: 'label', text: 'old' }
  ui.addEffect(old, 'status')
  ui.addEffect({ kind: 'label', text: 'new' }, 'status')
  ui.removeEffect(old)
  ui.paint()
  ui.paint()
  assert.deepEqual(
    events.filter((e) => e[0] === 'add').map((e) => e.at(-1)),
    ['new'],
  )
})

test('clean frames skip LCD and a failed transfer forces resynchronization', () => {
  const { ui, events, screen } = setup()
  ui.paint()
  ui.paint()
  assert.equal(events.filter((e) => e[0] === 'begin').length, 1)
  ui.binding.regions = (buffer, force) => {
    new Int16Array(buffer).set(force ? [0, 0, 320, 240] : [78, 81, 24, 24, 218, 84, 24, 24])
    return force ? 1 : 2
  }
  ui.paint()
  assert.deepEqual(events.filter((e) => e[0] === 'begin').slice(-2), [
    ['begin', 78, 81, 24, 24],
    ['begin', 218, 84, 24, 24],
  ])
  screen.send = () => {
    throw new Error('LCD')
  }
  assert.throws(() => ui.paint(), /LCD/)
  screen.send = () => {}
  ui.paint()
  assert.deepEqual(events.filter((e) => e[0] === 'begin').at(-1), ['begin', 0, 0, 320, 240])
})
