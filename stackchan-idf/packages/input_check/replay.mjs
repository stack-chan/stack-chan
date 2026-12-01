import assert from 'node:assert/strict'
import { execFileSync } from 'node:child_process'
import { mkdtempSync, writeFileSync, rmSync } from 'node:fs'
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
  const panel = new (await original('touch-panel-gesture')).GestureRecognizer()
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
      tap?.maxMovement ?? 0, tap?.position ?? 0].join(' '))
  }
  // Every pair of nonzero 3-zone Si12T samples, followed by release.
  for (let a = 1; a < 64; a++) for (let b = 1; b < 64; b++) {
    for (const v of [a, b]) sample('panel', v & 3, (v >> 2) & 3, v >> 4)
    sample('panel', 0, 0, 0, (a+b)%2 ? 250 : 251)
  }
  for (const pose of [[0,9,0],[9,0,0],[-9,0,0],[0,0,9],[0,0,-9],[0,-9,0],[0,0,0]]) {
    for (let i=0; i<4; i++) sample('imu', ...pose)
  }
  for (let i=0; i<40; i++) sample('imu', 0, i%2 ? 14 : 9, 0, 100)
  const binary = join(dir, process.platform === 'win32' ? 'replay.exe' : 'replay')
  execFileSync('g++', ['-std=c++17', resolve(import.meta.dirname, 'replay.cpp'), '-o', binary])
  const actual = execFileSync(binary, {input: rows.join('\n')+'\n', encoding:'utf8'}).trim().split(/\r?\n/)
  assert.deepEqual(actual, expected)
  console.log(rows.length + ' synthetic samples, ' + actual.length + ' matching events')
} finally {
  rmSync(dir, {recursive:true, force:true})
}
