import assert from 'node:assert/strict'
import { execFileSync } from 'node:child_process'
import { mkdtemp, readFile, rm } from 'node:fs/promises'
import { tmpdir } from 'node:os'
import { join } from 'node:path'
import test from 'node:test'
import { fileURLToPath } from 'node:url'
import {
  DIRECTIONS,
  handAtlasCellSize,
  SHAPES,
  SIDES,
} from '../../../host/modules/ui/components/hands/tools/atlas-layout.mjs'
import { hand, newFrame } from './tools/prop-drawing.mjs'

test('hand layers must agree on a square-cell layout with the runtime row and column counts', () => {
  const compact = { width: 608, height: 760 }
  assert.equal(handAtlasCellSize(compact, compact), 76)
  assert.throws(() => handAtlasCellSize({ ...compact, height: 761 }), /square cells/)
  assert.throws(() => handAtlasCellSize(compact, { ...compact, width: 704 }), /dimensions differ/)
})

test('all 80 authored hand poses render in their own atlas cells', () => {
  for (const side of SIDES) {
    for (const shape of SHAPES) {
      for (const direction of DIRECTIONS) {
        const canvas = newFrame(40, 40)
        hand(canvas, side, shape, direction, [20, 20], { size: 32 })
        const { data } = canvas.getContext('2d').getImageData(0, 0, 40, 40)
        assert(
          data.some((value, i) => i % 4 === 3 && value >= 128),
          `${side}/${shape}/${direction} is empty`,
        )
      }
    }
  }
})

test('the hand-prop atlas and sprite table match fresh Node.js output', async () => {
  const directory = await mkdtemp(join(tmpdir(), 'stackchan-hand-props-'))
  try {
    const generator = fileURLToPath(new URL('./tools/build-prop-atlas.mjs', import.meta.url))
    execFileSync(process.execPath, [generator, '--output-directory', directory])
    const files = [
      'sprites.js',
      ...['outer-mask', 'inner-mask', 'color-outline', 'color-fill', 'color-accent'].map(
        (layer) => `assets/hand-props-${layer}.png`,
      ),
    ]
    for (const file of files) {
      const [generated, committed] = await Promise.all([
        readFile(join(directory, file)),
        readFile(new URL(file, import.meta.url)),
      ])
      assert(
        file.endsWith('.js')
          ? generated.toString() === committed.toString().replaceAll('\r\n', '\n')
          : generated.equals(committed),
        `${file} is stale; rerun tools/build-prop-atlas.mjs`,
      )
    }
  } finally {
    await rm(directory, { recursive: true, force: true })
  }
})
