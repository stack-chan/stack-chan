import assert from 'node:assert/strict'
import { readFile } from 'node:fs/promises'
import test from 'node:test'
import { createBenchAnswer } from './bench/answer.js'

function fixture(bootTicks) {
  const queue = new Map()
  let ticks = bootTicks
  const timer = {
    set(fn, ms) {
      queue.set(fn, ms)
      return fn
    },
    clear(fn) {
      queue.delete(fn)
    },
  }
  const bench = createBenchAnswer(() => ticks, timer)
  return {
    bench,
    queue,
    setTicks(value) {
      ticks = value
    },
  }
}

test('only the private bench manifest adds the answer module', async () => {
  const load = async (path) => JSON.parse(await readFile(new URL(path, import.meta.url)))
  const normal = await load('./manifest.json')
  const local = await load('./manifest.local.example.json')
  const bench = await load('./bench/manifest.json')
  assert.deepEqual(local.include, ['./manifest.json'])
  assert.ok(!('phone-call/bench-answer' in normal.modules))
  assert.ok(!normal.include.some((path) => path.includes('bench')))
  assert.deepEqual(bench.include, ['../manifest.local.json'])
  assert.ok('phone-call/bench-answer' in bench.modules)
})

test('first ring consumes the boot grant and cancel invalidates even a queued callback', () => {
  const f = fixture(15000)
  let count = 0
  const cancel = f.bench.schedule(() => count++)
  const deliver = [...f.queue.keys()][0]
  assert.equal(f.queue.get(deliver), 1500)
  cancel()
  deliver()
  assert.equal(
    f.bench.schedule(() => count++),
    undefined,
  )
  assert.equal(count, 0)
})

test('one valid ring answers once, never after deadline, wrap or fixture shutdown', () => {
  const healthy = fixture(500)
  let count = 0
  const cancel = healthy.bench.schedule(() => count++)
  const fire = [...healthy.queue.keys()][0]
  healthy.setTicks(2000)
  fire()
  fire()
  cancel()
  assert.equal(count, 1)
  for (const early of [0, 120000]) {
    const delayed = fixture(1500)
    delayed.bench.schedule(() => assert.fail('late answer'))
    const deliver = [...delayed.queue.keys()][0]
    delayed.setTicks(early)
    deliver()
  }
  for (const ticks of [119000, 121000, -1, -0x80000000]) {
    const late = fixture(ticks)
    assert.equal(
      late.bench.schedule(() => assert.fail('outside boot window')),
      undefined,
    )
  }
  const wrapped = fixture(500)
  const expire = [...wrapped.queue.keys()][0]
  expire()
  wrapped.setTicks(1000)
  assert.equal(
    wrapped.bench.schedule(() => assert.fail('reopened after tick wrap')),
    undefined,
  )
  const closed = fixture(1000)
  closed.bench.close()
  assert.equal(
    closed.bench.schedule(() => assert.fail('closed')),
    undefined,
  )
})
