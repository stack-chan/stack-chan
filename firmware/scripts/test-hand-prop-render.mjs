import assert from 'node:assert/strict'
import { spawnSync } from 'node:child_process'
import { mkdirSync, readFileSync, writeFileSync } from 'node:fs'
import path from 'node:path'
import { buildOutputDirectory } from './lib/build-output.mjs'

const sdk = process.env.MODDABLE
assert.ok(sdk, 'Set MODDABLE to the Moddable SDK')
const directory = path.join(buildOutputDirectory, 'hand-prop-render')
mkdirSync(directory, { recursive: true })

function run(command, args, timeout) {
  const result = spawnSync(command, args, { encoding: 'utf8', maxBuffer: 20_000_000, timeout })
  assert.ifError(result.error)
  assert.equal(result.status, 0, result.stdout + result.stderr)
  return result.stdout + result.stderr
}

const flags = run('pkg-config', ['--cflags', '--libs', 'glib-2.0']).trim().split(/\s+/)
const runner = path.join(directory, 'screen-runner')
run('cc', [
  '-DmxLinux=1',
  '-Wall',
  '-Wextra',
  '-Werror',
  `-I${sdk}/build/simulators/modules`,
  'scripts/jitome-face-screen.c',
  '-o',
  runner,
  ...flags,
  '-ldl',
])
writeFileSync(path.join(directory, 'build.log'), run('npm', ['run', 'test:hand-prop-render:build']))
const log = run(
  runner,
  [path.join(buildOutputDirectory, 'bin/lin/m5stack/debug/hand-prop-render/mc.so'), directory, '7', '0', '256'],
  15_000,
)
writeFileSync(path.join(directory, 'render.log'), log)
assert.match(log, /^POST HAND PROP RENDER COMPLETE$/m)

function load(frame) {
  return readFileSync(path.join(directory, `frame-${String(frame).padStart(3, '0')}.rgba`))
}

const cases = [...log.matchAll(/^POST CASE (\S+) ([\d ]+)$/gm)]
assert.deepEqual(
  cases.map((entry) => entry[1]),
  [
    'sing',
    'read-book',
    'play-guitar',
    'drink-mug',
    'play-bongos',
    'scratch-record',
    'type-keyboard',
    'pilot-joysticks',
    'turn-wheel',
    'take-photo',
    'whisk-bowl',
    'paint-brush',
    'water-plant',
    'use-magnifier',
  ],
)
const baseline = load(0)
let nextFrame = 1
function readRedrawPair(label) {
  const partial = load(nextFrame++)
  assert.ok(partial.equals(load(nextFrame++)), `${label}: partial redraw differs from full redraw`)
  return partial
}

function hasColoredPixels(image) {
  for (let offset = 0; offset < image.length; offset += 4) {
    if (image.readUInt32LE(offset) === baseline.readUInt32LE(offset)) continue
    const blue = image[offset]
    const green = image[offset + 1]
    const red = image[offset + 2]
    if (Math.max(red, green, blue) - Math.min(red, green, blue) >= 24) return true
  }
  return false
}

const captures = []
const cycleStarts = []
for (const [, name, durations] of cases) {
  const holds = durations.split(' ').map(Number)
  const first = nextFrame
  const start = readRedrawPair(`${name} start`)
  assert.ok(hasColoredPixels(start), `${name} should draw a colored prop`)
  assert.ok(!cycleStarts.some((image) => image.equals(start)), `${name} should be distinct`)
  cycleStarts.push(start)
  for (let step = 1; step <= holds.length; step++) {
    const image = readRedrawPair(`${name} frame ${step}`)
    if (step === 1) assert.ok(!start.equals(image), `${name} should animate`)
    if (step === holds.length) assert.ok(start.equals(image), `${name} should loop`)
  }
  captures.push({ name, frames: holds.map((holdMs, i) => ({ frame: first + i * 2, holdMs })) })
}

assert.ok(readRedrawPair('tap wraparound').equals(cycleStarts[0]), 'a full tap cycle should return to the first prop')
const recolored = readRedrawPair('palette change')
const original = readRedrawPair('palette restored')
assert.ok(original.equals(cycleStarts[0]), 'restoring the palette should restore the original colors')
const closeMarker = log.indexOf('POST MOD CLOSED')
assert.ok(closeMarker >= 0, 'the sample should finish closing')
const firstClosedFrame = [...log.slice(0, closeMarker).matchAll(/^FRAME [0-9a-f]+$/gm)].length
assert.ok(firstClosedFrame >= nextFrame, 'closing should begin after the tap wraparound')
nextFrame = firstClosedFrame
assert.ok(readRedrawPair('MOD close').equals(baseline), 'closing the MOD should erase the last prop')

const mono = readRedrawPair('palette-only hand')
let handPixels = 0
let propPixels = 0
for (let offset = 0; offset < baseline.length; offset += 4) {
  const background = baseline.readUInt32LE(offset)
  const hand = mono.readUInt32LE(offset)
  const before = original.readUInt32LE(offset)
  const after = recolored.readUInt32LE(offset)
  if (hand !== background) {
    assert.equal(after, hand, 'the colored animation should use the same palette hand as a two-mask animation')
    if (before !== after) handPixels++
  } else {
    assert.equal(before, after, 'the color of pixels outside the hand should stay fixed')
    if (before !== background) propPixels++
  }
}
assert.ok(handPixels > 0 && propPixels > 0, 'the scene should contain a recolored hand and a fixed-color prop')

const placements = [...log.matchAll(/^POST POSITION (\d+) (\d+) (\d+) (\d+)$/gm)]
assert.equal(placements.length, 2)
for (const placement of placements) {
  const [x, y, width, height] = placement.slice(1).map(Number)
  const image = readRedrawPair(`position ${x},${y}`)
  let changedPixels = 0
  for (let pixel = 0; pixel < image.length / 4; pixel++) {
    const offset = pixel * 4
    if (image.readUInt32LE(offset) === baseline.readUInt32LE(offset)) continue
    const px = pixel % 320
    const py = Math.floor(pixel / 320)
    assert.ok(px >= x && px < x + width && py >= y && py < y + height, 'pixels outside the position should match')
    changedPixels++
  }
  assert.ok(changedPixels > 0, 'the positioned pose should be visible')
}
assert.ok(readRedrawPair('player close').equals(baseline), 'closing the player should erase the positioned pose')

assert.equal([...log.matchAll(/^FRAME [0-9a-f]+$/gm)].length, nextFrame, log)
writeFileSync(path.join(directory, 'captures.json'), JSON.stringify(captures))
console.log(
  'PASS: all 14 animations cycle and redraw correctly. The hand follows the palette independently of the prop.',
)
