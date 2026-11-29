import { readFile } from 'node:fs/promises'
import { createCanvas, loadImage } from '@napi-rs/canvas'

export const SCREEN_WIDTH = 320
export const SCREEN_HEIGHT = 240
export const PRIMARY = '#ff0000'
export const SECONDARY = '#00ff00'
export const OUTLINE = '#0000ff'
export const FILL = '#ffff00'
export const ACCENT = '#00ffff'

const CELL = 88
const SIDES = ['right', 'left']
const SHAPES = ['fist', 'point', 'peace', 'open', 'side-open']
const DIRECTIONS = ['up', 'up-right', 'right', 'down-right', 'down', 'down-left', 'left', 'up-left']
const HAND_ASSETS = new URL('../../../../host/modules/ui/components/hands/assets/', import.meta.url)
const markerRgb = [PRIMARY, SECONDARY, OUTLINE, FILL, ACCENT].map((color) => {
  const rgb = Number.parseInt(color.slice(1), 16)
  return [rgb >> 16, (rgb >> 8) & 255, rgb & 255]
})

export function newFrame(width = SCREEN_WIDTH, height = SCREEN_HEIGHT) {
  return createCanvas(width, height)
}

export function radians(degrees) {
  return (degrees * Math.PI) / 180
}

function paint(ctx, { fill, outline, width = 1 }) {
  if (fill) {
    ctx.fillStyle = fill
    ctx.fill()
  }
  if (outline) {
    ctx.strokeStyle = outline
    ctx.lineWidth = width
    ctx.stroke()
  }
}

function boxDimensions([left, top, right, bottom], inset) {
  return [left + inset, top + inset, right - left + 1 - 2 * inset, bottom - top + 1 - 2 * inset]
}

export function rectangle(ctx, box, options) {
  ctx.beginPath()
  ctx.rect(...boxDimensions(box, options.outline ? (options.width ?? 1) / 2 : 0))
  paint(ctx, options)
}

export function roundedRectangle(ctx, box, options) {
  const inset = options.outline ? (options.width ?? 1) / 2 : 0
  ctx.beginPath()
  ctx.roundRect(...boxDimensions(box, inset), Math.max(0, options.radius - inset))
  paint(ctx, options)
}

export function ellipse(ctx, box, options) {
  const [x, y, w, h] = boxDimensions(box, options.outline ? (options.width ?? 1) / 2 : 0)
  ctx.beginPath()
  ctx.ellipse(x + w / 2, y + h / 2, w / 2, h / 2, 0, 0, 2 * Math.PI)
  paint(ctx, options)
}

export function arc(ctx, box, start, end, { fill, width = 1 }) {
  const [x, y, w, h] = boxDimensions(box, width / 2)
  ctx.beginPath()
  ctx.ellipse(x + w / 2, y + h / 2, w / 2, h / 2, 0, radians(start), radians(end))
  paint(ctx, { outline: fill, width })
}

function trace(ctx, points) {
  ctx.beginPath()
  ctx.moveTo(...points[0])
  for (const point of points.slice(1)) ctx.lineTo(...point)
}

export function polygon(ctx, points, { fill, outline, width = 1 }) {
  trace(ctx, points)
  ctx.closePath()
  paint(ctx, { fill })
  if (outline) {
    ctx.save()
    ctx.clip()
    paint(ctx, { outline, width: width * 2 })
    ctx.restore()
  }
}

export function line(ctx, points, { fill, width = 1, joint = 'miter' }) {
  ctx.save()
  ctx.translate(0.5, 0.5)
  trace(ctx, points)
  ctx.lineJoin = joint
  paint(ctx, { outline: fill, width })
  ctx.restore()
}

export function framePixels(canvas) {
  const { width, height } = canvas
  const { data } = canvas.getContext('2d').getImageData(0, 0, width, height)
  const pixels = new Uint8Array(width * height)
  for (let p = 0; p < pixels.length; p++) {
    const i = p * 4
    if (data[i + 3] < 128) continue
    let nearest = Infinity
    for (const [j, [r, g, b]] of markerRgb.entries()) {
      const distance = (data[i] - r) ** 2 + (data[i + 1] - g) ** 2 + (data[i + 2] - b) ** 2
      if (distance < nearest) {
        nearest = distance
        pixels[p] = j + 1
      }
    }
  }
  return pixels
}

export async function openMask(file) {
  const image = await loadImage(await readFile(file))
  const canvas = newFrame(image.width, image.height)
  canvas.getContext('2d').drawImage(image, 0, 0)
  return canvas
}

export function maskPixels(mask, [x, y, w, h], width = w, height = h) {
  const ctx = newFrame(width, height).getContext('2d')
  ctx.imageSmoothingQuality = 'high'
  ctx.drawImage(mask, x, y, w, h, 0, 0, width, height)
  return ctx.getImageData(0, 0, width, height).data
}

function maskBounds(mask, col, row) {
  const { data } = mask.getContext('2d').getImageData(col, row, CELL, CELL)
  let left = CELL
  let right = 0
  let top = CELL
  let bottom = 0
  for (let y = 0; y < CELL; y++) {
    for (let x = 0; x < CELL; x++) {
      if (data[(y * CELL + x) * 4 + 3] < 128) continue
      left = Math.min(left, x)
      right = Math.max(right, x + 1)
      top = Math.min(top, y)
      bottom = Math.max(bottom, y + 1)
    }
  }
  return [col + left, row + top, right - left, bottom - top]
}

const [outer, inner] = await Promise.all(
  ['outer', 'inner'].map((layer) => openMask(new URL(`hands-${layer}-mask.png`, HAND_ASSETS))),
)
const sprites = new Map()

function handSprite(side, shape, direction, size) {
  const key = `${side}/${shape}/${direction}/${size}`
  if (sprites.has(key)) return sprites.get(key)
  const [sideIndex, shapeIndex, column] = [SIDES.indexOf(side), SHAPES.indexOf(shape), DIRECTIONS.indexOf(direction)]
  if (sideIndex < 0 || shapeIndex < 0 || column < 0) throw new Error(`Unknown hand sprite: ${key}`)
  const bounds = maskBounds(outer, column * CELL, (sideIndex * SHAPES.length + shapeIndex) * CELL)
  const [, , w, h] = bounds
  if (w <= 0 || h <= 0) throw new Error(`Empty hand sprite: ${key}`)
  const scale = size / Math.max(w, h)
  const width = Math.round(w * scale)
  const height = Math.round(h * scale)
  const sprite = newFrame(width, height)
  const ctx = sprite.getContext('2d')
  const layer = ctx.createImageData(width, height)
  const outline = maskPixels(outer, bounds, width, height)
  const fill = maskPixels(inner, bounds, width, height)
  for (let i = 0; i < layer.data.length; i += 4) {
    if (outline[i + 3] < 128) continue
    layer.data.set(fill[i + 3] >= 128 ? markerRgb[1] : markerRgb[0], i)
    layer.data[i + 3] = 255
  }
  ctx.putImageData(layer, 0, 0)
  sprites.set(key, sprite)
  return sprite
}

export function hand(canvas, side, shape, direction, [x, y], { size, roll = 0, heightScale = 1 }) {
  const sprite = handSprite(side, shape, direction, size)
  const ctx = canvas.getContext('2d')
  ctx.save()
  ctx.imageSmoothingEnabled = false
  ctx.translate(x, y)
  ctx.scale(1, heightScale)
  ctx.rotate(-radians(roll))
  ctx.drawImage(sprite, -Math.floor(sprite.width / 2), -Math.floor(sprite.height / 2))
  ctx.restore()
}
