import assert from 'node:assert/strict'
import { registerHooks } from 'node:module'
import { test } from 'node:test'
import { neckRotation } from './pose.js'

const modules = new Map([
  ['mod-kit', 'data:text/javascript,export const defineMod = (spec) => spec'],
  ['pose-sync-pose', new URL('./pose.js', import.meta.url).href],
  ['pose-sync-text', new URL('./message-text.js', import.meta.url).href],
  ['timer', 'data:text/javascript,export default {}'],
])
const hook = registerHooks({
  resolve(specifier, context, nextResolve) {
    return nextResolve(modules.get(specifier) ?? specifier, context)
  },
})
const { default: mod } = await import('./mod.js')
const { default: timer } = await import('timer')
hook.deregister()

function setup(motion) {
  let selectMode
  let tick
  let opened = 0
  const sent = []
  const warnings = []
  timer.repeat = (callback) => {
    tick = callback
    return callback
  }
  timer.clear = () => {
    tick = undefined
  }
  mod.setup({
    motion,
    connectivity: {
      localPeer: {
        async open() {
          opened++
          return {
            ok: true,
            value: {
              async broadcast(type, payload) {
                sent.push({ type, payload })
              },
              close() {},
              subscribe() {},
            },
          }
        },
      },
    },
    lifecycle: { closed: false, onClose() {} },
    log: { warn: (message) => warnings.push(message) },
    ui: {
      drawer: {
        addDrawerButton({ callback }) {
          selectMode = callback
        },
      },
      showBalloon() {},
    },
  })
  return { selectMode, tick: () => tick(), sent, warnings, openCount: () => opened }
}

test('neck poses carry finite numeric yaw and pitch', () => {
  assert.deepEqual(neckRotation({ y: 0, p: -0.25, r: 1 }), { y: 0, p: -0.25, r: 0 })
  for (const payload of [null, {}, { y: '', p: 0 }, { y: Infinity, p: 0 }, { y: 0, p: NaN }]) {
    assert.equal(neckRotation(payload), undefined)
  }
})

test('Leader waits for fresh angles, skips overlapping ticks and discards a refresh after Stop', async () => {
  let finishRefresh
  let yaw = 0
  let reads = 0
  let refreshes = 0
  const { selectMode, tick, sent } = setup({
    async refreshPose() {
      refreshes++
      yaw = await new Promise((resolve) => {
        finishRefresh = resolve
      })
    },
    get pose() {
      reads++
      return { body: { rotation: { y: yaw, p: -0.4 } } }
    },
  })
  await selectMode('leader')
  await tick()
  assert.equal(refreshes, 1)
  assert.equal(reads, 0)
  assert.deepEqual(sent, [])
  finishRefresh(0.1)
  await new Promise(setImmediate)
  assert.equal(reads, 0)
  assert.deepEqual(sent, [])

  const firstBroadcast = tick()
  assert.equal(refreshes, 2)
  finishRefresh(0.2)
  await firstBroadcast
  assert.deepEqual(sent[0], { type: 'pose', payload: { y: 0.2, p: -0.4, r: 0 } })

  const pendingTick = tick()
  await selectMode('stopped')
  const sentCount = sent.length
  finishRefresh(0.7)
  await pendingTick
  assert.equal(reads, 1)
  assert.equal(sent.length, sentCount)
})

test('Leader refuses to start when switching from Follower fails to release torque', async () => {
  const { selectMode, warnings, openCount } = setup({
    async refreshPose() {},
    async setTorque(enabled) {
      if (!enabled) return { ok: false, error: { message: 'servo busy' } }
      return { ok: true }
    },
  })
  await selectMode('follower')
  assert.equal(openCount(), 1)
  await selectMode('leader')
  assert.equal(openCount(), 1)
  assert.ok(warnings.some((w) => /torque release failed/.test(w)))
})

test('Leader warns and leaves the radio stopped when pose refresh is unavailable', async () => {
  const { selectMode, sent, warnings, openCount } = setup({})
  await selectMode('leader')
  assert.equal(openCount(), 0)
  assert.deepEqual(sent, [])
  assert.match(warnings[0], /Leader mode requires motion\.refreshPose/)
})

test('Stop retries torque release after both an unsuccessful result and an exception', async () => {
  const torqueChanges = []
  const { selectMode, warnings } = setup({
    async setTorque(enabled) {
      torqueChanges.push(enabled)
      if (torqueChanges.length === 2) return { ok: false, error: { message: 'release rejected' } }
      if (torqueChanges.length === 3) throw new Error('release threw')
      return { ok: true }
    },
  })
  await selectMode('follower')
  await selectMode('stopped')
  await selectMode('stopped')
  await selectMode('stopped')
  await selectMode('stopped')
  assert.deepEqual(torqueChanges, [true, false, false, false])
  assert.match(warnings[0], /release rejected/)
  assert.match(warnings[1], /release threw/)
})
