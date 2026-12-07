import assert from 'node:assert/strict'
import { registerHooks } from 'node:module'
import { test } from 'node:test'
import type { ButtonInputEvent } from '../../modules/input/input-event.js'

const hooks = registerHooks({
  resolve(specifier, context, next) {
    if (specifier === 'input-event' || specifier === 'time') {
      const path = specifier === 'time' ? 'testing/fakes/time' : 'input/input-event'
      return { url: new URL(`../../modules/${path}.js`, import.meta.url).href, shortCircuit: true }
    }
    return next(specifier, context)
  },
})
const { StackchanRuntimeInput } = await import('../runtime-input.js')
hooks.deregister()

test('a throwing power button subscriber does not block the next subscriber', () => {
  const rawButton = { read: () => 1, onChanged() {} }
  const runtime = new StackchanRuntimeInput({ button: { power: rawButton } })
  const button = runtime.button?.power
  assert.ok(button)
  const received: ButtonInputEvent[] = []
  button.subscribe(() => {
    throw new Error('MOD callback failed')
  })
  button.subscribe((event) => received.push(event))
  rawButton.onChanged()
  assert.equal(received.length, 1)
  assert.equal(received[0].name, 'power')
  assert.equal(received[0].pressed, true)
  runtime.close()
})
