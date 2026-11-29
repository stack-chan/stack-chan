import { mkdirSync, readFileSync, writeFileSync } from 'node:fs'
import { basename, join } from 'node:path'
import { fileURLToPath } from 'node:url'
import { parseArgs } from 'node:util'
import { createCanvas } from '@napi-rs/canvas'
import { GifReader, GifWriter } from 'omggif'

const firmware = fileURLToPath(new URL('../../../../', import.meta.url))
const screenWidth = 320
const screenHeight = 240
const gap = 2
const background = 0x242424
const previews = [
  ['hand-effects', [2, 2]],
  ['hand-effects-music-and-controls', [3, 2]],
  ['hand-effects-tools', [3, 2]],
]

function readCaptures(directory) {
  return JSON.parse(readFileSync(join(directory, 'captures.json'), 'utf8')).map(({ name, frames }) => {
    if (frames.length < 2) throw new Error(`${name}: expected an animated capture`)
    const track = frames.map(({ frame, holdMs }) => {
      if (!Number.isInteger(holdMs) || holdMs <= 0 || holdMs % 10) {
        throw new Error(`${name}: GIF timing requires positive multiples of 10 ms`)
      }
      const source = join(directory, `frame-${String(frame).padStart(3, '0')}.rgba`)
      const capture = readFileSync(source)
      const pixels = new Uint32Array(screenWidth * screenHeight)
      if (capture.length !== pixels.length * 4) throw new Error(`${source}: expected a 320×240 BGRX capture`)
      for (let pixel = 0; pixel < pixels.length; pixel++) {
        pixels[pixel] = capture.readUInt32LE(pixel * 4) & 0xffffff
      }
      return { pixels, holdMs }
    })
    return { name, track }
  })
}

function makePreview(group, rows) {
  const width = Math.max(...rows) * (screenWidth + gap) - gap
  const height = rows.length * (screenHeight + gap) - gap
  const positions = rows.flatMap((count, row) =>
    Array.from({ length: count }, (_, column) => ({
      x: Math.floor((width - count * (screenWidth + gap) + gap) / 2) + column * (screenWidth + gap),
      y: row * (screenHeight + gap),
    })),
  )

  const colors = new Set([background])
  for (const { track } of group) {
    for (const { pixels } of track) {
      for (const color of pixels) colors.add(color)
    }
  }
  if (colors.size > 256) throw new Error('The combined captures have more colors than GIF can preserve')
  const palette = [...colors].sort((left, right) => left - right)
  const indices = new Map(palette.map((color, index) => [color, index]))
  const paletteSize = 2 ** Math.max(1, Math.ceil(Math.log2(palette.length)))
  while (palette.length < paletteSize) palette.push(0)

  const periods = group.map(({ track }) => track.reduce((total, frame) => total + frame.holdMs, 0))
  const duration = Math.max(...periods) * 2
  const changes = new Map([[duration, []]])
  function schedule(time, change) {
    const existing = changes.get(time)
    if (existing) existing.push(change)
    else changes.set(time, [change])
  }
  for (const [index, { track }] of group.entries()) {
    const position = positions[index]
    const indexed = track.map(({ pixels, holdMs }) => ({
      pixels: Uint8Array.from(pixels, (color) => indices.get(color)),
      holdMs,
    }))
    let time = 0
    while (time + periods[index] <= duration) {
      for (const frame of indexed) {
        schedule(time, { pixels: frame.pixels, ...position })
        time += frame.holdMs
      }
    }
    if (time < duration) schedule(time, { pixels: indexed[0].pixels, ...position })
  }

  const canvas = new Uint8Array(width * height).fill(indices.get(background))
  const times = [...changes.keys()].sort((left, right) => left - right)
  const frames = []
  for (let index = 0; index < times.length - 1; index++) {
    const time = times[index]
    for (const { pixels, x, y } of changes.get(time)) {
      for (let row = 0; row < screenHeight; row++) {
        const start = row * screenWidth
        canvas.set(pixels.subarray(start, start + screenWidth), (y + row) * width + x)
      }
    }
    frames.push({ pixels: canvas.slice(), holdMs: times[index + 1] - time })
  }
  return { width, height, palette, frames }
}

function framePatch(previous, current, width, height) {
  if (!previous) return { x: 0, y: 0, width, height, pixels: current }
  let left = width
  let top = height
  let right = 0
  let bottom = 0
  for (let y = 0; y < height; y++) {
    for (let x = 0; x < width; x++) {
      const offset = y * width + x
      if (previous[offset] === current[offset]) continue
      left = Math.min(left, x)
      right = Math.max(right, x + 1)
      top = Math.min(top, y)
      bottom = Math.max(bottom, y + 1)
    }
  }
  if (left >= right) return undefined
  const patchWidth = right - left
  const patchHeight = bottom - top
  const pixels = new Uint8Array(patchWidth * patchHeight)
  for (let row = 0; row < patchHeight; row++) {
    const start = (top + row) * width + left
    pixels.set(current.subarray(start, start + patchWidth), row * patchWidth)
  }
  return { x: left, y: top, width: patchWidth, height: patchHeight, pixels }
}

function encodePreview({ width, height, palette, frames }) {
  const patches = []
  let previous
  for (const { pixels, holdMs } of frames) {
    const patch = framePatch(previous, pixels, width, height)
    if (patch) patches.push({ ...patch, holdMs })
    else patches.at(-1).holdMs += holdMs
    previous = pixels
  }
  const capacity = 1024 + patches.reduce((size, patch) => size + patch.pixels.length * 2 + 32, 0)
  const output = new Uint8Array(capacity)
  const writer = new GifWriter(output, width, height, { palette, loop: 0 })
  for (const patch of patches) {
    const delay = patch.holdMs / 10
    if (delay > 0xffff) throw new Error('GIF delay is longer than the format supports')
    writer.addFrame(patch.x, patch.y, patch.width, patch.height, patch.pixels, { delay, disposal: 1 })
  }
  const length = writer.end()
  if (length > capacity) throw new Error('GIF exceeded the encoder buffer')
  return output.subarray(0, length)
}

function verifyPreview(filename, data, { width, height, palette, frames }) {
  const gif = new GifReader(data)
  if (gif.loopCount() !== 0 || gif.width !== width || gif.height !== height) {
    throw new Error(`${filename}: expected a looping GIF at the preview dimensions`)
  }
  const decoded = new Uint8Array(width * height * 4)
  let index = 0
  let elapsed = 0
  let end = 0
  for (const { pixels, holdMs } of frames) {
    if (elapsed === end) {
      const frame = gif.frameInfo(index)
      if (frame.disposal !== 1) throw new Error(`${filename}: expected retained GIF pixels between frames`)
      gif.decodeAndBlitFrameRGBA(index++, decoded)
      end += frame.delay * 10
    }
    elapsed += holdMs
    if (elapsed > end) throw new Error(`${filename}: GIF timing differs from the capture`)
    for (let pixel = 0; pixel < pixels.length; pixel++) {
      const offset = pixel * 4
      const color = (decoded[offset] << 16) | (decoded[offset + 1] << 8) | decoded[offset + 2]
      if (decoded[offset + 3] !== 255 || color !== palette[pixels[pixel]]) {
        throw new Error(`${filename}: GIF pixels differ from the capture at ${elapsed - holdMs} ms`)
      }
    }
  }
  if (elapsed !== end || index !== gif.numFrames()) {
    throw new Error(`${filename}: GIF duration differs from the capture`)
  }
  console.log(`${filename}: ${width}x${height}, ${index} frames, ${elapsed} ms`)
}

function makeContactSheet(group) {
  const rowHeight = screenHeight + 20
  const sheet = createCanvas(3 * (screenWidth + gap) - gap, rowHeight * group.length)
  const context = sheet.getContext('2d')
  context.fillStyle = '#242424'
  context.fillRect(0, 0, sheet.width, sheet.height)
  context.fillStyle = 'white'
  context.font = '10px sans-serif'
  const image = context.createImageData(screenWidth, screenHeight)
  for (const [row, { name, track }] of group.entries()) {
    const y = row * rowHeight
    context.fillText(name, 8, y + 14)
    for (const [column, index] of [0, Math.floor(track.length / 2), track.length - 1].entries()) {
      const { pixels } = track[index]
      for (let pixel = 0; pixel < pixels.length; pixel++) {
        const color = pixels[pixel]
        const offset = pixel * 4
        image.data[offset] = color >> 16
        image.data[offset + 1] = (color >> 8) & 255
        image.data[offset + 2] = color & 255
        image.data[offset + 3] = 255
      }
      context.putImageData(image, column * (screenWidth + gap), y + 20)
    }
  }
  return sheet.toBuffer('image/png')
}

function main() {
  const { values } = parseArgs({
    options: {
      'capture-directory': { type: 'string', default: join(firmware, 'dist/hand-prop-render') },
      'output-directory': { type: 'string', default: join(firmware, 'docs/images') },
      'contact-directory': { type: 'string' },
      help: { type: 'boolean', short: 'h' },
    },
  })
  if (values.help) {
    console.log(
      'Build previews from the Piu hand-prop render test captures.\n' +
        'Usage: node make-preview-gifs.mjs [--capture-directory PATH] [--output-directory PATH] [--contact-directory PATH]',
    )
    return
  }
  const captures = readCaptures(values['capture-directory'])
  const counts = previews.map(([, rows]) => rows.reduce((total, count) => total + count, 0))
  const expected = counts.reduce((total, count) => total + count, 0)
  if (captures.length !== expected) throw new Error(`Expected captures for all ${expected} animations`)
  const outputDirectory = values['output-directory']
  const contactDirectory = values['contact-directory']
  mkdirSync(outputDirectory, { recursive: true })
  if (contactDirectory) mkdirSync(contactDirectory, { recursive: true })
  let start = 0
  for (const [index, [name, rows]] of previews.entries()) {
    const end = start + counts[index]
    const group = captures.slice(start, end)
    const preview = makePreview(group, rows)
    const destination = join(outputDirectory, `${name}.gif`)
    const data = encodePreview(preview)
    verifyPreview(basename(destination), data, preview)
    writeFileSync(destination, data)
    if (contactDirectory) writeFileSync(join(contactDirectory, `${name}-contact.png`), makeContactSheet(group))
    start = end
  }
}

main()
