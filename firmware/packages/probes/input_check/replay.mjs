import assert from 'node:assert/strict'
import { execFileSync } from 'node:child_process'
import { mkdtempSync, readFileSync, writeFileSync, rmSync } from 'node:fs'
import { tmpdir } from 'node:os'
import { join, resolve } from 'node:path'
import { pathToFileURL } from 'node:url'

const dir = mkdtempSync(join(tmpdir(), 'physical-input-'))
try {
  async function original(name) {
    const file = join(dir, name + '.mts')
    writeFileSync(file, execFileSync('git', ['show', 'c8fc50f1:firmware/host/modules/input/' + name + '.ts']))
    return import(pathToFileURL(file))
  }
  const { GestureRecognizer } = await original('touch-panel-gesture')
  const panel = new GestureRecognizer()
  const imu = new (await original('imu-motion')).MotionRecognizer()
  const rows = [], expected = []
  const panelCodes = ['press', 'release', 'forwardSwipe', 'backwardSwipe']
  const imuCodes = ['shake', 'fallenForward', 'fallenBackward', 'fallenLeft', 'fallenRight', 'upsideDown']
  let ticks = 0
  function sample(source, x, y, z, delay = 50) {
    ticks += delay
    rows.push([source, ticks, x, y, z].join(' '))
    const touch = source === 'panel'
    const event = touch ? panel.update([x,y,z], ticks) : imu.update({accelerometer:{x,y,z}}, ticks)
    if (!event) return
    const code = (touch ? panelCodes : imuCodes).indexOf(event.type)
    assert(code >= 0)
    const tap = event.tap
    expected.push([ticks, touch ? 2 : 4, code, Number(Boolean(tap)), tap?.durationMs ?? 0,
      tap?.maxMovement ?? 0, tap?.position ?? 0, touch ? panel.getPosition([x,y,z]) : 0, touch ? Math.max(x,y,z) : 0].join(' '))
  }
  const capture = process.argv[2]
  const delivered = []
  const modulus = 2 ** 32
  // Both captures run for 60 seconds. Compare ticks relative to their first sample.
  let origin
  function elapsed(value) {
    assert(Number.isSafeInteger(value) && value >= -(2 ** 31) && value < modulus, 'invalid clock tick')
    return ((value % modulus) - origin + modulus * 2) % modulus
  }
  if (capture) {
    const plan = process.argv[3]?.split(',')
    assert(plan?.length && plan.every(name => [...panelCodes, ...imuCodes].includes(name)),
      'supply the ordered gesture names from the trial plan')
    const observed = []
    const receipts = []
    let session = 'waiting'
    const sources = new Set()
    for (const line of readFileSync(capture, 'utf8').split(/\r?\n/)) {
      const match = line.replace(/\x1b\[[0-9;]*m/g, '').match(/physical-input: (.*)$/)
      if (!match) continue
      const [kind, ...fields] = match[1].trim().split(/\s+/)
      if (kind === 'begin' || kind === 'end') {
        assert.equal(session, kind === 'begin' ? 'waiting' : 'active')
        session = kind === 'begin' ? 'active' : 'done'
        continue
      }
      assert.equal(session, 'active')
      assert(fields.every(value => Number.isFinite(Number(value))))
      if (kind === 'event') {
        assert.equal(fields.length, 10)
        const [input, source, code, ...payload] = fields.map(Number)
        const raw = payload.pop()
        assert(Number.isSafeInteger(raw) && raw >= -(2 ** 31), 'invalid observer tick')
        const at = elapsed(input)
        const index = delivered.length
        const row = [at, source, code, ...payload].join(' ')
        assert.equal(row, expected[index], 'callback must follow its matching sample')
        receipts.push({raw, at})
        delivered.push(row)
        observed.push((source === 2 ? panelCodes : imuCodes)[code])
        continue
      }
      assert(['imu', 'accel', 'panel'].includes(kind))
      assert.equal(fields.length, 4)
      const [t, x, y, z] = fields.map(Number)
      origin ??= t % modulus
      const at = elapsed(t)
      assert(at >= ticks && at <= 60000, 'sample outside ordered capture window')
      sources.add(kind === 'accel' ? 'imu' : kind)
      const accel = v => Math.fround(Math.fround(v) * Math.fround(9.80665))
      if (kind === 'imu') sample(kind, accel(z), accel(x), accel(y), at-ticks)
      else sample(kind === 'accel' ? 'imu' : kind, x, y, z, at-ticks)
    }
    assert.equal(session, 'done')
    assert.equal(sources.size, 2)
    assert(expected.length > 0, 'no gestures in trial')
    assert.deepEqual(delivered, expected)
    assert.deepEqual(observed, plan)

    // Align the observer once. A full-width clock retains its epoch across all callbacks.
    const fullWidth = receipts.some(({raw}) => raw >= modulus)
    const first = receipts[0].raw
    const firstElapsed = elapsed(first % modulus)
    let previous = 0
    for (const {raw, at} of receipts) {
      let received
      if (fullWidth) {
        const delta = raw - first
        assert(raw >= 0 && delta >= 0 && delta <= 60500, 'observer outside capture window')
        received = firstElapsed + delta
      } else {
        received = elapsed(raw)
      }
      assert(received >= at && received - at <= 500, 'delivery outside 0..500 ms')
      assert(received >= previous, 'observer clock moved backward')
      previous = received
    }
  } else {
    // Every pair of nonzero 3-zone Si12T samples, followed by release.
    for (let a = 1; a < 64; a++) for (let b = 1; b < 64; b++) {
      for (const v of [a, b]) sample('panel', v & 3, (v >> 2) & 3, v >> 4)
      sample('panel', 0, 0, 0, (a+b)%2 ? 250 : 251)
    }
    for (const pose of [[0,9,0],[9,0,0],[-9,0,0],[0,0,9],[0,0,-9],[0,-9,0],[0,0,0]]) {
      for (let i=0; i<4; i++) sample('imu', ...pose)
    }
    for (let i=0; i<40; i++) sample('imu', 0, i%2 ? 14 : 9, 0, 100)
  }
  const binary = join(dir, process.platform === 'win32' ? 'replay.exe' : 'replay')
  const firmware = resolve(import.meta.dirname, '../../..')
  const core = join(firmware, 'core')
  const abi = join(firmware, 'abi/include')
  const object = join(dir, 'gestures.o')
  execFileSync('gcc', ['-std=c11', '-I', core, '-I', abi, '-c', join(core, 'input/gestures.c'), '-o', object])
  execFileSync('g++', ['-std=c++17', '-I', core, '-I', abi, '-I', join(firmware, 'ports/esp_idf/main'),
    resolve(import.meta.dirname, 'tests/replay.cpp'), object, '-o', binary])
  const actual = execFileSync(binary, {input: rows.join('\n')+'\n', encoding:'utf8'}).trim().split(/\r?\n/)
  assert.deepEqual(actual, expected)
  console.log(rows.length + (capture ? ' captured samples, ' : ' synthetic samples, ') + actual.length + ' matching events')
} finally {
  rmSync(dir, {recursive:true, force:true})
}
