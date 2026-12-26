import { readFile, writeFile } from 'node:fs/promises'
import { join } from 'node:path'
import { fileURLToPath } from 'node:url'
import { parseArgs } from 'node:util'
import { createCanvas, loadImage } from '@napi-rs/canvas'

import { DIRECTIONS, handAtlasCellSize, SHAPES, SIDES } from './atlas-layout.mjs'

const openRow = SHAPES.indexOf('open')
const sideOpenRow = SHAPES.indexOf('side-open')
const heightScale = 0.6

async function loadCanvas(filename) {
  const image = await loadImage(await readFile(filename))
  const canvas = createCanvas(image.width, image.height)
  canvas.getContext('2d').drawImage(image, 0, 0)
  return canvas
}

function replaceRow(atlas, offset, cell) {
  const context = atlas.getContext('2d')
  const source = createCanvas(cell, cell)
  source.getContext('2d').drawImage(atlas, 0, (openRow + offset) * cell, cell, cell, 0, 0, cell, cell)
  const y = (sideOpenRow + offset) * cell
  context.clearRect(0, y, atlas.width, cell)
  for (let direction = 0; direction < DIRECTIONS.length; direction++) {
    const x = direction * cell
    context.save()
    context.beginPath()
    context.rect(x, y, cell, cell)
    context.clip()
    context.translate(x + cell / 2, y + cell / 2)
    context.rotate((direction * Math.PI * 2) / DIRECTIONS.length)
    context.scale(1, heightScale)
    context.imageSmoothingQuality = 'high'
    context.drawImage(source, -cell / 2, -cell / 2)
    context.restore()
  }
}

function updatePreview(preview, outer, inner, offset, cell) {
  const y = (sideOpenRow + offset) * cell
  const { width } = preview
  const context = preview.getContext('2d')
  context.fillStyle = '#e7ebf1'
  context.fillRect(0, y, width, cell)
  const strip = createCanvas(width, cell)
  const stripContext = strip.getContext('2d')
  for (const [atlas, color] of [
    [outer, '#111827'],
    [inner, '#ffffff'],
  ]) {
    stripContext.clearRect(0, 0, width, cell)
    stripContext.drawImage(atlas, 0, y, width, cell, 0, 0, width, cell)
    stripContext.globalCompositeOperation = 'source-in'
    stripContext.fillStyle = color
    stripContext.fillRect(0, 0, width, cell)
    stripContext.globalCompositeOperation = 'source-over'
    context.drawImage(strip, 0, y)
  }
  context.fillStyle = '#afb5c0'
  context.fillRect(0, y, width, 1)
  for (let x = 0; x < width; x += cell) context.fillRect(x, y, 1, cell)
}

const { values } = parseArgs({
  options: {
    'assets-directory': { type: 'string', default: fileURLToPath(new URL('../assets/', import.meta.url)) },
  },
})
const paths = ['hands-outer-mask.png', 'hands-inner-mask.png', 'hands-preview.png'].map((name) =>
  join(values['assets-directory'], name),
)
const canvases = await Promise.all(paths.map(loadCanvas))
const [outer, inner, preview] = canvases
const cell = handAtlasCellSize(outer, inner, preview)
for (let side = 0; side < SIDES.length; side++) {
  const offset = side * SHAPES.length
  replaceRow(outer, offset, cell)
  replaceRow(inner, offset, cell)
  for (const mask of [outer, inner]) {
    const ctx = mask.getContext('2d')
    const y = (offset + sideOpenRow) * cell
    const row = ctx.getImageData(0, y, mask.width, cell)
    for (let i = 3; i < row.data.length; i += 4) row.data[i] = row.data[i] >= 128 ? 255 : 0
    ctx.putImageData(row, 0, y)
  }
  updatePreview(preview, outer, inner, offset, cell)
}
await Promise.all(paths.map(async (path, index) => writeFile(path, await canvases[index].encode('png'))))
