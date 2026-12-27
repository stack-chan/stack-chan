import assert from 'node:assert/strict'
import { registerHooks } from 'node:module'
import test from 'node:test'
import setupInput from './setup-input.js'

const drivers = {
  'embedded:io/audio/out': `
    export default class {
      constructor(options) { globalThis.watch.writable = options.onWritable }
      start() {}
      stop() {}
      write() { globalThis.watch.writes++ }
      close() { globalThis.watch.closes++ }
    }`,
  'pins/audioout-original': `
    export class Mixer {
      numChannels = 1
      bitsPerSample = 16
      sampleRate = 16000
      mix() { globalThis.watch.duringMix?.() }
      close() { globalThis.watch.mixerCloses++ }
    }`,
}
const hooks = registerHooks({
  resolve(name, context, next) {
    if (Object.hasOwn(drivers, name)) return next(`data:text/javascript,${encodeURIComponent(drivers[name])}`, context)
    return next(name, context)
  },
})
const { default: Output } = await import('./audioout.js')
hooks.deregister()

test('a stop or close inside mix prevents late writes and releases the driver once', () => {
  const watch = { writes: 0, closes: 0, mixerCloses: 0 }
  globalThis.watch = watch
  const output = new Output({})
  output.start()
  watch.writable(64)
  watch.duringMix = () => output.stop()
  watch.writable(64)
  output.start()
  watch.duringMix = () => output.close()
  watch.writable(64)
  watch.writable(64)
  output.close()
  assert.equal(watch.writes, 1)
  assert.equal(watch.closes, 1)
  assert.equal(watch.mixerCloses, 1)
  delete globalThis.watch
})

test('board buttons expose logical pressed events and can detach the handler', () => {
  const pins = []
  class Button {
    constructor() {
      pins.push(this)
    }
  }
  globalThis.device = { peripheral: { button: { A: Button, B: Button } } }
  setupInput()
  const events = []
  globalThis.button.a.onChanged = function () {
    events.push(Boolean(this.read()))
  }
  for (const pressed of [true, false]) {
    pins[0].pressed = pressed
    pins[0].onChanged()
  }
  globalThis.button.a.onChanged = undefined
  assert.deepEqual(events, [true, false])
  assert.equal(pins[0].onChanged, undefined)
  delete globalThis.button
  delete globalThis.device
})
