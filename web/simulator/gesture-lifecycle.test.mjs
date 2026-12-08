import assert from 'node:assert/strict'
import { readFile } from 'node:fs/promises'
import test from 'node:test'

import { SimulatorEngine, WasmView } from '../src/services/simulator/simulator-engine.mjs'
import { createHostGestureBridge } from './bridge.mjs'
import { createMemoryModStorage } from './mod-storage.mjs'

test('a restarted simulator and newly installed MOD each launch with empty gesture queues', async (t) => {
  globalThis.ImageData = class {}
  t.after(() => delete globalThis.ImageData)
  const gestures = createHostGestureBridge()
  const storage = createMemoryModStorage()
  const modStorage = {
    ...storage,
    async loadInstalledMod() {
      gestures.push('head-pet')
      return storage.loadInstalledMod()
    },
  }
  const screen = {
    width: 1,
    height: 1,
    addEventListener() {},
    removeEventListener() {},
    getContext: () => ({ clearRect() {} }),
  }
  const view = new WasmView({
    scene: { markScreenDirty() {} },
    screen,
    modStorage,
    hostBridge: { Gestures: gestures.Gestures },
    clearGestures: gestures.clear,
  })
  t.after(() => view.dispose())

  const launches = []
  const memory = new ArrayBuffer(64 * 1024)
  view.mc = { HEAP8: new Int8Array(memory), HEAPU8: new Uint8Array(memory), _malloc: () => 4 }
  view.fxMainLaunch = (_width, _height, archive) => {
    launches.push([archive, view.runtime.host.Gestures.read(0), view.runtime.host.Gestures.read(1)])
    return 0
  }
  const engine = Object.assign(Object.create(SimulatorEngine.prototype), {
    wasmView: view,
    modStorage,
    gestureBridge: gestures,
    onModStatus() {},
  })

  gestures.push('shake')
  gestures.push('head-pet')
  await engine.restart()

  gestures.push('shake')
  gestures.push('head-tap')
  const bytes = await readFile(new URL('./samples/stackchan-sample-mod.xsa', import.meta.url))
  await engine.installMod(new File([bytes], 'sample.xsa'))

  assert.deepEqual(launches, [[undefined, 0, 0], [4, 0, 0]])
  gestures.push('head-tap')
  assert.equal(gestures.Gestures.read(0), 0)
  assert.deepEqual([gestures.Gestures.read(1), gestures.Gestures.read(1), gestures.Gestures.read(1)], [1, 2, 0])
})
