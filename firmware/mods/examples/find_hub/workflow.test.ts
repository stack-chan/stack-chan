import assert from 'node:assert/strict'
import { registerHooks } from 'node:module'
import { test } from 'node:test'
import type { FindHubSession, FindHubSnapshot, ModFindHubCapability } from 'find-hub-types'
import type { AsyncResult } from 'stackchan-result'
import type { FindHubViewState, ModOperationError } from './workflow.js'

const resultModule = new URL('../../../host/modules/util/result.js', import.meta.url)
const hooks = registerHooks({
  resolve(specifier, context, next) {
    return next(specifier === 'stackchan-result' ? resultModule.href : specifier, context)
  },
})
const { err, ok } = await import('stackchan-result')
const { createFindHubWorkflow } = await import('./workflow.js')
hooks.deregister()

const deviceId = '01234567-abcd-4123-8123-123456789abc'
const denied = err<ModOperationError>({ code: 'connectivity-failed', message: 'Unavailable' })

function fixture(
  options: {
    open?: ModFindHubCapability['open']
    enableRadio?: FindHubSession['enableRadio']
    playLocalTone?: (hz: number, ms: number) => AsyncResult<void, ModOperationError>
  } = {},
) {
  let time = 0
  let snapshot: FindHubSnapshot = {
    deviceId,
    radioState: 'off',
    registered: true,
    provisioned: true,
    separated: false,
    ownerRecordLocked: false,
    cryptoSelfTestPassed: true,
    ringing: 'none',
    identifyActive: false,
    recoveryActive: false,
    statusText: 'Radio off',
  }
  const views: FindHubViewState[] = []
  const actions: string[] = []
  const tones: number[][] = []
  const listeners = new Set<(value: FindHubSnapshot) => void>()
  function update(patch: Partial<FindHubSnapshot>) {
    snapshot = { ...snapshot, ...patch }
    for (const listener of listeners) listener(snapshot)
    return ok(snapshot)
  }
  const session: FindHubSession = {
    deviceId,
    getSnapshot: () => snapshot,
    subscribe(listener) {
      listeners.add(listener)
      return () => {
        listeners.delete(listener)
      }
    },
    enableRadio: options.enableRadio ?? (() => update({ radioState: 'beaconing', statusText: 'Beaconing' })),
    disableRadio: () => update({ radioState: 'off', statusText: 'Radio off' }),
    stopSound() {
      actions.push('stop')
      return update({ ringing: 'none' })
    },
    allowIdentify() {
      actions.push('identify')
      return update({ identifyActive: true, statusText: 'Identify active' })
    },
    allowKeyRecovery() {
      actions.push('recover')
      return update({ recoveryActive: true, statusText: 'Recovery active' })
    },
    eraseOwner() {
      actions.push('erase')
      return update({ provisioned: false, radioState: 'off', statusText: 'Owner cleared' })
    },
    close() {
      actions.push('close')
      return ok(undefined)
    },
    [Symbol.dispose]() {
      this.close()
    },
  }
  const workflow = createFindHubWorkflow({
    findHub: { deviceId, open: options.open ?? (async () => ok(session)) },
    playLocalTone(hz, ms) {
      tones.push([hz, ms])
      return options.playLocalTone?.(hz, ms) ?? Promise.resolve(ok(undefined))
    },
    now: () => time,
    log: { warn: assert.fail },
    onViewChanged: (view) => views.push(view),
  })
  return {
    workflow,
    update,
    views,
    actions,
    tones,
    session,
    listeners,
    advance: (ms: number) => {
      time += ms
    },
  }
}

test('startup publishes the Host ID and tracks snapshot changes', async () => {
  const { workflow, update, views } = fixture()
  assert.deepEqual(
    await workflow.start(),
    ok({
      available: true,
      deviceId,
      shortDeviceId: '01234567',
      statusText: 'Radio off',
      radioActive: false,
      ringing: false,
      identifyConfirming: false,
      provisioned: true,
      ownerRecordLocked: false,
    }),
  )
  update({ ownerRecordLocked: true, statusText: 'Owner record unreadable' })
  assert.equal(views.at(-1)?.ownerRecordLocked, true)
  assert.equal(views.at(-1)?.statusText, 'Owner record unreadable')
  assert.deepEqual(await fixture({ open: async () => denied }).workflow.start(), denied)
})

test('radio toggle reports both resulting states and forwards errors', async () => {
  const { workflow } = fixture()
  await workflow.start()
  assert.equal(workflow.toggleRadio().ok, true)
  assert.equal(workflow.getViewState().radioActive, true)
  assert.equal(workflow.toggleRadio().ok, true)
  assert.equal(workflow.getViewState().radioActive, false)

  const failing = fixture({ enableRadio: () => denied }).workflow
  await failing.start()
  assert.deepEqual(failing.toggleRadio(), denied)
  assert.equal(failing.getViewState().radioActive, false)
})

test('test tone uses Host audio and stop routes through the session for either ring source', async () => {
  const { promise, resolve } = Promise.withResolvers<Awaited<AsyncResult<void, ModOperationError>>>()
  const { workflow, update, actions, tones } = fixture({ playLocalTone: () => promise })
  await workflow.start()
  const playing = workflow.toggleSound()
  assert.deepEqual(tones, [[1500, 1000]])
  assert.equal(workflow.getViewState().ringing, true)
  assert.equal((await workflow.toggleSound()).ok, true)
  resolve(ok(undefined))
  assert.equal((await playing).ok, true)
  assert.equal(workflow.getViewState().ringing, false)
  update({ ringing: 'beacon' })
  assert.equal((await workflow.toggleSound()).ok, true)
  assert.equal(workflow.getViewState().ringing, false)
  assert.deepEqual(actions, ['stop', 'stop'])
  assert.equal(tones.length, 1)

  const failing = fixture({ playLocalTone: async () => denied }).workflow
  await failing.start()
  assert.deepEqual(await failing.toggleSound(), denied)
  assert.equal(failing.getViewState().ringing, false)
})

test('identify requires a second hold completion within 10 seconds and re-arms after expiry', async () => {
  const { workflow, actions, advance } = fixture()
  await workflow.start()
  workflow.toggleRadio()
  assert.equal(workflow.pressIdentify().ok, true)
  assert.equal(workflow.getViewState().statusText, 'Hold Identify again within 10s')
  assert.deepEqual(actions, [])
  advance(10000)
  assert.equal(workflow.getViewState().identifyConfirming, false)
  assert.equal(workflow.getViewState().statusText, 'Beaconing')
  assert.equal(workflow.pressIdentify().ok, true)
  assert.deepEqual(actions, [])
  advance(9999)
  assert.equal(workflow.pressIdentify().ok, true)
  assert.equal(workflow.getViewState().identifyConfirming, false)
  assert.deepEqual(actions, ['identify'])
})

test('key recovery and owner erasure forward to the session', async () => {
  const { workflow, actions } = fixture()
  await workflow.start()
  workflow.toggleRadio()
  assert.equal(workflow.pressKeyRecovery().ok, true)
  assert.equal(workflow.pressEraseOwner().ok, true)
  assert.equal(workflow.getViewState().provisioned, false)
  assert.equal(workflow.getViewState().radioActive, false)
  assert.deepEqual(actions, ['recover', 'erase'])
})

test('close unsubscribes, releases once and rejects further operations', async () => {
  const { workflow, listeners, actions } = fixture()
  await workflow.start()
  assert.equal(listeners.size, 1)
  assert.deepEqual(workflow.close(), ok(undefined))
  assert.deepEqual(workflow.close(), ok(undefined))
  assert.equal(listeners.size, 0)
  assert.deepEqual(actions, ['close'])
  const closed = err({ code: 'context-closed', message: 'Find Hub session is closed' })
  assert.deepEqual(await workflow.start(), closed)
  assert.deepEqual(workflow.toggleRadio(), closed)
  assert.deepEqual(await workflow.toggleSound(), closed)
  assert.deepEqual(workflow.pressIdentify(), closed)
  assert.deepEqual(workflow.pressKeyRecovery(), closed)
  assert.deepEqual(workflow.pressEraseOwner(), closed)
})

test('close releases a session that opens after teardown', async () => {
  const pending = Promise.withResolvers<Awaited<ReturnType<ModFindHubCapability['open']>>>()
  const { workflow, listeners, actions, session, views } = fixture({ open: () => pending.promise })
  const starting = workflow.start()
  workflow.close()
  pending.resolve(ok(session))
  assert.deepEqual(await starting, err({ code: 'context-closed', message: 'Find Hub session is closed' }))
  assert.equal(listeners.size, 0)
  assert.deepEqual(views, [])
  assert.deepEqual(actions, ['close'])
})
