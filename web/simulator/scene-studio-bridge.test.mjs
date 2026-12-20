import assert from 'node:assert/strict'
import test from 'node:test'

import { WasmView } from '../src/services/simulator/simulator-engine.mjs'

function createView(sceneStudio) {
  const calls = []
  const view = new WasmView({
    screen: { addEventListener() {}, removeEventListener() {} },
    sceneStudio,
  })
  view.mc = {
    _stackchanSceneStudioUpdate() {
      calls.push(JSON.parse(view.runtime.state.sceneStudioFrame))
      delete view.runtime.state.sceneStudioFrame
    },
  }
  view.fxMainIdle = () => calls.push('idle')
  view.readiness.start({ status: 'empty' })
  return { view, calls }
}

test('Scene Studio forwards only the latest paused frame after Host readiness and releases it on clear', (t) => {
  const { view, calls } = createView(true)
  t.after(() => view.dispose())

  const frame = { effect: 'thinking', effectStartedMs: 2500 }
  view.setSceneStudioFrame(frame, 2600)
  view.setSceneStudioFrame(frame, 2800)
  view.idle(1)
  assert.deepEqual(calls, ['idle'])

  view.readiness.onTrace('[main] app behaviors ready')
  view.idle(2)
  assert.deepEqual(calls, ['idle', { frame, positionMs: 2800 }, 'idle'])

  calls.length = 0
  view.setSceneStudioFrame(frame, 2800)
  view.idle(3)
  view.setSceneStudioFrame(undefined, 0)
  view.idle(4)
  assert.deepEqual(calls, ['idle', { frame: null, positionMs: 0 }, 'idle'])
})

test('the default simulator neither opts into Studio boot nor submits scrub frames', (t) => {
  const { view, calls } = createView(false)
  t.after(() => view.dispose())

  view.setSceneStudioFrame({ effectStartedMs: 0 }, 0)
  view.readiness.onTrace('[main] app behaviors ready')
  view.idle(1)
  assert.deepEqual(view.runtime.state, {})
  assert.deepEqual(calls, ['idle'])
})

test('Studio rejects an older simulator build before launching its Host', (t) => {
  const { view, calls } = createView(true)
  t.after(() => view.dispose())
  view.mc = {}
  view.fxMainLaunch = () => assert.fail('launched incompatible firmware')

  assert.throws(() => view.launch(), /WASM のビルド成果物を更新/)
  view.idle(1)
  assert.deepEqual(calls, [])
})

test('restarting Studio resets the renderer after quitting the old firmware', async (t) => {
  t.mock.method(console, 'log', () => {})
  const events = []
  const { view } = createView(true)
  t.after(() => view.dispose())
  view.clearGestures = () => {}
  view.fxMainQuit = () => events.push('quit')
  view.screen.getContext = () => ({ clearRect() {} })
  view.scene = { resetDriverRotation: () => events.push('neutral'), markScreenDirty() {} }
  view.installSavedModArchive = async () => ({ result: { status: 'empty' } })
  view.fxMainLaunch = () => {}
  view.launch = () => events.push('launch')

  await view.restart()
  assert.deepEqual(events, ['quit', 'neutral', 'launch'])
})
