import assert from 'node:assert/strict'
import { readFile } from 'node:fs/promises'
import test from 'node:test'
import vm from 'node:vm'

// Execute the app with its actual UI callbacks and persistence, backed by
// in-memory peripherals. Over-the-air behaviour is checked by inspect_gatt.py.
async function boot(preferences = new Map(), selfTestPasses = true, registered = false) {
  let ms = 0
  let server
  let repeat
  const sounds = []
  const timers = new Map()
  const context = vm.createContext({ Uint8Array, DataView, ArrayBuffer, trace() {}, device: { sensor: { IMU: class {} } } })
  class BufferWithString extends ArrayBuffer {
    static fromString(text) { return Uint8Array.from(Buffer.from(text)).buffer }
  }
  context.ArrayBuffer = BufferWithString
  class View {
    constructor(_, options) { Object.assign(this, options); if (this.Behavior) this.behavior = new this.Behavior() }
    captureTouch() {}
    hit() { return true }
  }
  class Server {
    constructor() { server = this; this.localAddress = new ArrayBuffer(6); this.writeAuthorizationEnabled = registered }
    startPrivateAdvertising(options, address) { this.startAdvertising(options); this.addressBytes = new Uint8Array(address) }
    startAdvertising(options) { this.ad = options.advertisingData }
    stopAdvertising() { delete this.ad }
    close() { this.closed = true }
    disconnect() {}
  }
  const imports = {
    'bleserver': { default: Server },
    'btutils': { uuid: ([str]) => str },
    'mc/config': { default: registered ? { findHub: {
      modelId: '000000', antiSpoofingKey: '01'.repeat(32), manufacturer: 'Fixture', model: 'Fixture', calibratedPower: -10,
    } } : {} },
    'piu/MC': { Application: View, Behavior: class {}, Column: View, Label: View, Skin: View, Style: View },
    'embedded:crypt/random': { default: class { counter = 0; read(n) { return new Uint8Array(n).fill(++this.counter).buffer } } },
    'time': { default: { get ticks() { return ms }, delta: (a, b) => b - a } },
    'timer': { default: {
      repeat(cb) { repeat = cb },
      set(cb) { const id = Symbol(); timers.set(id, cb); return id },
      clear(id) { timers.delete(id) },
    } },
    'preference': { default: {
      get: (_, key) => preferences.get(key), set: (_, key, v) => preferences.set(key, v),
      delete: (_, key) => preferences.delete(key),
    } },
    'pins/audioout': { default: class {
      constructor({ sampleRate }) { this.sampleRate = sampleRate }
      start() { sounds.push(true) }
      close() { sounds.push(false) }
      enqueue() {}
    } },
    'find-hub/crypto-moddable': { default: {
      eid: () => ({ identifier: new Uint8Array(20), flagMask: 97 }),
      sha256: () => new Uint8Array(32),
    } },
    'find-hub/vectors': { checkCryptoVectors() { if (!selfTestPasses) throw new Error('mismatch') } },
  }
  const aliases = {
    'findhub-store': 'owner-store', 'findhub-speaker': 'ring-speaker', 'find-hub/crypto': 'crypto',
  }
  const modules = new Map()
  async function load(name) {
    if (modules.has(name)) return modules.get(name)
    let mod
    if (imports[name]) {
      const entries = Object.entries(imports[name])
      mod = new vm.SyntheticModule(entries.map(([k]) => k), function () {
        for (const [k,v] of entries) this.setExport(k, v)
      }, { context })
    } else {
      const source = await readFile(new URL('./' + (aliases[name] ?? name) + '.js', import.meta.url), 'utf8')
      mod = new vm.SourceTextModule(source, { context, identifier: name })
    }
    modules.set(name, mod)
    return mod
  }
  const main = await load('main')
  await main.link(load)
  await main.evaluate()
  const controls = main.namespace.default.contents[0].contents
  return {
    status: () => controls[0].string,
    tap(label, holdMs = 0) {
      const control = controls.find(row => row.string === label)
      control.behavior.onTouchBegan(control, 0, 1, 1, ms)
      ms += holdMs
      control.behavior.onTouchEnded(control, 0, 1, 1)
    },
    advance(dt) { ms += dt; repeat() },
    get server() { return server },
    sounds,
  }
}

test('manually enabled test radio exposes no identifier and closes after five minutes, even when connected', async () => {
  const preferences = new Map()
  const app = await boot(preferences)
  assert.equal(app.status(), 'Crypto self-test passed / radio off')
  assert.equal(app.server, undefined)
  app.tap('Enable radio')
  app.server.onReady()
  assert.equal(app.server.ad.flags, 6)
  assert.deepEqual(Object.keys(app.server.ad), ['flags'])
  app.server.onConnected({ connection: 1 })
  app.advance(300000)
  assert.equal(app.server.closed, true)
  assert.equal(preferences.get('enabled'), false)
  assert.equal((await boot(preferences)).server, undefined)
})

test('local sound and physical reset work without registration or BLE', async () => {
  const record = JSON.stringify({ keys: [[4, ...Array(15).fill(1)]],
    beacon: { eik: Array(32).fill(2), protection: false, skipRingAuth: false } })
  const prefs = new Map([['owner-v1', record], ['enabled', false]])
  const app = await boot(prefs)
  app.tap('Test / stop sound')
  app.tap('Test / stop sound')
  assert.deepEqual(app.sounds, [true, false])
  app.tap('Hold 5s: erase owner', 4999)
  assert.equal(prefs.get('owner-v1'), record)
  app.tap('Hold 5s: erase owner', 5000)
  assert.equal(prefs.has('owner-v1'), false)
  assert.equal(prefs.get('enabled'), false)
})

test('a failed power-on crypto self-test prevents radio use', async () => {
  const app = await boot(new Map(), false)
  app.tap('Enable radio')
  assert.equal(app.server, undefined)
  assert.equal(app.status(), 'Crypto self-test FAILED / radio off')
})


test('a separated tracker resumes its saved address and keeps beaconing during postboot clock sync', async () => {
  const address = [8, 7, 6, 5, 4, 3]
  const prefs = new Map([
    ['enabled', true],
    ['owner-v1', JSON.stringify({
      keys: [[4, ...Array(15).fill(1)]], beacon: { eik: Array(32).fill(2), protection: true },
      address: { address, addressSince: 0 },
    })],
  ])
  const app = await boot(prefs, true, true)
  app.server.onReady()
  assert.deepEqual([...app.server.addressBytes], address)
  assert.equal(app.server.ad.serviceDataUUID16.uuid, 'FEAA')
  assert.equal(app.server.ad.serviceDataUUID16.data[0], 0x41)
  app.advance(4000)
  assert.notDeepEqual([...app.server.addressBytes], address)
  assert.equal(app.server.ad.serviceDataUUID16.uuid, 'FE2C')
  app.advance(1000)
  assert.deepEqual([...app.server.addressBytes], address)
  assert.equal(app.server.ad.serviceDataUUID16.uuid, 'FEAA')
  app.tap('Disable radio')
  assert.equal((await boot(prefs, true, true)).server, undefined)
  assert.ok(prefs.has('owner-v1'))
})

test('a corrupt owner record keeps the radio off until it is erased locally', async () => {
  const prefs = new Map([['owner-v1', 'bad record'], ['enabled', true]])
  const app = await boot(prefs)
  app.tap('Enable radio')
  assert.equal(app.server, undefined)
  assert.equal(prefs.get('owner-v1'), 'bad record')
  app.tap('Hold 5s: erase owner', 5000)
  app.tap('Enable radio')
  app.server.onReady()
  assert.equal(app.status(), 'Local GATT test / no beacon')
})
