import assert from 'node:assert/strict'
import { registerHooks } from 'node:module'
import { resolve } from 'node:path'
import { test } from 'node:test'
import { pathToFileURL } from 'node:url'

test('SCServo serializes both axes and dates retried feedback from the earliest request', async () => {
  const base = pathToFileURL(`${resolve('host/modules/motion')}/`)
  const writes: { id: number; at: number }[] = []
  const rx: number[] = []
  let received: () => void
  class Serial {
    constructor(options: { onReadable: () => void }) {
      received = options.onReadable.bind(this)
    }
    read(bytes: Uint8Array) {
      const batch = rx.splice(0, bytes.length)
      bytes.set(batch)
      return batch.length
    }
    write(packet: Uint8Array) {
      writes.push({ id: packet[2], at: Date.now() })
    }
  }
  const platform = {
    'embedded:io/serial': Serial,
    timer: { set: setTimeout, clear: clearTimeout },
    time: {
      get ticks() {
        return Date.now()
      },
      delta: (a: number, b: number) => b - a,
    },
    'mc/config': {},
  }
  Object.assign(globalThis, { scservoPlatform: platform, trace() {} })
  const modules = ['guarded-servo-read', 'servo-bus', 'servo-command-error', 'servo-read-window', 'single-wait-slot']
  const hooks = registerHooks({
    resolve(name, context, next) {
      if (name in platform)
        return {
          url: `data:text/javascript,export default globalThis.scservoPlatform[${JSON.stringify(name)}]`,
          shortCircuit: true,
        }
      if (modules.includes(name)) return { url: new URL(`internal/${name}.ts`, base).href, shortCircuit: true }
      return next(name, context)
    },
  })
  const waitForWrites = async (count: number) => {
    const start = Date.now()
    while (writes.length < count && Date.now() - start < 500) await new Promise((done) => setTimeout(done, 1))
    assert.equal(writes.length, count)
  }
  function reply(id: number, ...data: number[]) {
    const bytes = [id, data.length + 2, 0, ...data]
    rx.push(255, 255, ...bytes, ~bytes.reduce((sum, v) => sum + v, 0) & 255)
    received()
  }
  try {
    const { default: Servo } = await import(new URL('protocols/scservo.ts', base).href)
    const pan = new Servo({ id: 1, guardedReads: true }),
      tilt = new Servo({ id: 2, guardedReads: true })
    const done: number[] = []
    pan.setRawPosition(500, (error?: Error) => {
      assert.ifError(error)
      done.push(1)
    })
    tilt.setRawPosition(510, (error?: Error) => {
      assert.ifError(error)
      done.push(2)
    })
    assert.deepEqual(
      writes.map((w) => w.id),
      [1],
    )
    reply(2)
    assert.deepEqual(done, [])
    reply(1)
    await waitForWrites(2)
    assert.deepEqual(
      writes.map((w) => w.id),
      [1, 2],
    )
    reply(2)
    assert.deepEqual(done, [1, 2])

    let issue = 0
    const result = new Promise<void>((resolve) =>
      pan.readRawPosition((r: { success: boolean; value: { position: number; issuedAt: number } }) => {
        assert.equal(r.success, true)
        assert.equal(r.value.position, 510)
        issue = r.value.issuedAt
        resolve()
      }),
    )
    await waitForWrites(3)
    await waitForWrites(4)
    reply(1)
    assert.equal(issue, 0)
    reply(1, 1, 254)
    await result
    assert.ok(issue <= writes[2].at && issue < writes[3].at)
    const fresh = new Promise<boolean>((resolve) =>
      pan.readRawPosition((r: { success: boolean }) => resolve(r.success)),
    )
    await waitForWrites(5)
    reply(1, 2, 0)
    assert.ok(await fresh)
  } finally {
    hooks.deregister()
  }
})
