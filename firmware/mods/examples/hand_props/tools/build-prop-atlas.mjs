import { mkdir, writeFile } from 'node:fs/promises'
import { join } from 'node:path'
import { fileURLToPath } from 'node:url'
import { parseArgs } from 'node:util'
import { frames as musicAndControls } from './music-and-controls.mjs'
import {
  ACCENT,
  arc,
  ellipse,
  FILL,
  framePixels,
  hand,
  line,
  maskPixels,
  newFrame,
  OUTLINE,
  openMask,
  polygon,
  radians,
  roundedRectangle,
  SCREEN_HEIGHT,
  SCREEN_WIDTH,
} from './prop-drawing.mjs'
import { frames as toolsAndProps } from './tools-and-props.mjs'

const MOD = new URL('../', import.meta.url)
const ASSETS = new URL('assets/', MOD)
const ATLAS_MAX_WIDTH = 1024
const BOOK_WIDTH = 232
const BOOK_HEIGHT = 64
const PAGE_RISE = 24
const PAGE_HEIGHT = 41
const PAGE_COUNT = 5
const PROP_COLORS = {
  sing: ['#6681a8', '#313a59', '#fc83bf'],
  'read-book': ['#ad625b', '#eb8a62', '#ffe4af'],
  'play-guitar': ['#963e3d', '#f2a448', '#ffddb0'],
  'drink-mug': ['#227f82', '#53c6ae', '#cff9e7'],
  'play-bongos': ['#8b4548', '#cb764b', '#ffda8b'],
  'scratch-record': ['#7a5ec2', '#39315b', '#6ee0d8'],
  'type-keyboard': ['#445d9a', '#86b5db', '#f4d782'],
  'pilot-joysticks': ['#655292', '#a89adf', '#ed896f'],
  'turn-wheel': ['#797d98', '#465170', '#f6be69'],
  'take-photo': ['#6b627f', '#aa80d4', '#ffd56a'],
  'whisk-bowl': ['#4a7f91', '#75c8c6', '#faf0bc'],
  'paint-brush': ['#786391', '#f3dab3', '#d8517c'],
  'water-plant': ['#a56449', '#63b765', '#68c8ed'],
  'use-magnifier': ['#62839d', '#ebdabb', '#63c78c'],
}

const BOOK_COVER_SEGMENTS = [
  [64, 6, 92, 8, 116, 17],
  [140, 8, 168, 6, 196, 8],
  [196, 59],
  [165, 57, 139, 58, 116, 62],
  [93, 58, 67, 57, 36, 59],
  [36, 8],
]

function note(ctx, x, y, beamed) {
  ellipse(ctx, [x, y + 11, x + 7, y + 16], { fill: ACCENT })
  line(
    ctx,
    [
      [x + 6, y + 13],
      [x + 6, y],
    ],
    { fill: ACCENT, width: 2 },
  )
  if (beamed) {
    line(
      ctx,
      [
        [x + 6, y + 1],
        [x + 16, y - 2],
        [x + 16, y + 10],
      ],
      { fill: ACCENT, width: 2 },
    )
    ellipse(ctx, [x + 10, y + 9, x + 17, y + 14], { fill: ACCENT })
  } else {
    arc(ctx, [x + 6, y, x + 13, y + 7], 270, 360, { fill: ACCENT, width: 2 })
  }
}

function singing(bob, noteRise, beamed) {
  const canvas = newFrame()
  const ctx = canvas.getContext('2d')
  const x = 181 + Math.floor(bob / 3)
  const y = 179 - bob
  const angle = 55 + bob
  const along = Math.sin(radians(angle))
  const down = Math.cos(radians(angle))

  const micPoint = (length, offset = 0) => [
    Math.round(x + length * along + offset * down),
    Math.round(y + length * down - offset * along),
  ]

  polygon(ctx, [micPoint(9, -6), micPoint(9, 6), micPoint(56, 4), micPoint(56, -4)], {
    fill: FILL,
    outline: OUTLINE,
    width: 2,
  })
  ellipse(ctx, [x - 12, y - 12, x + 12, y + 12], { fill: FILL, outline: OUTLINE, width: 3 })
  for (const [length, width] of [
    [-5, 6],
    [0, 8],
    [5, 6],
  ]) {
    line(ctx, [micPoint(length, -width), micPoint(length, width)], { fill: OUTLINE, width: 2 })
  }
  hand(canvas, 'right', 'fist', 'up-left', micPoint(33), { size: 32, roll: angle - 45 })
  note(ctx, 188, 128 - noteRise, beamed)
  return canvas
}

function coverPath(ctx) {
  ctx.beginPath()
  ctx.moveTo(36, 8)
  for (const segment of BOOK_COVER_SEGMENTS) {
    if (segment.length === 2) ctx.lineTo(...segment)
    else ctx.bezierCurveTo(...segment)
  }
  ctx.closePath()
}

function bookCover() {
  const cover = newFrame(BOOK_WIDTH, BOOK_HEIGHT + 1)
  const ctx = cover.getContext('2d')
  coverPath(ctx)
  ctx.fillStyle = FILL
  ctx.fill()
  ctx.strokeStyle = OUTLINE
  ctx.lineJoin = 'round'
  ctx.lineWidth = 4
  ctx.stroke()
  ctx.save()
  ctx.translate(116, 33)
  ctx.scale(0.92, 0.82)
  ctx.translate(-116, -33)
  coverPath(ctx)
  ctx.fillStyle = ACCENT
  ctx.fill()
  ctx.restore()
  line(
    ctx,
    [
      [116, 17],
      [116, 62],
    ],
    { fill: OUTLINE, width: 4 },
  )
  return cover
}

const cover = bookCover()
const [pageOuter, pageInner] = await Promise.all(
  ['outer', 'inner'].map((layer) => openMask(new URL(`reading-page-${layer}.png`, ASSETS))),
)

function reading(page) {
  const book = newFrame(BOOK_WIDTH, PAGE_RISE + cover.height)
  const draw = book.getContext('2d')
  const source = [page * BOOK_WIDTH, 0, BOOK_WIDTH, PAGE_HEIGHT]
  const outlines = maskPixels(pageOuter, source)
  const interior = maskPixels(pageInner, source)
  const pixels = draw.createImageData(BOOK_WIDTH, PAGE_HEIGHT)
  for (let i = 0; i < pixels.data.length; i += 4) {
    if (outlines[i + 3] < 128 && interior[i + 3] < 128) continue
    pixels.data.set(interior[i + 3] >= 128 ? [0, 255, 255, 255] : [0, 0, 255, 255], i)
  }
  draw.putImageData(pixels, 0, 0)
  draw.drawImage(cover, 0, PAGE_RISE)
  const canvas = newFrame()
  const ctx = canvas.getContext('2d')
  ctx.imageSmoothingEnabled = false
  ctx.drawImage(book, (SCREEN_WIDTH - 184) / 2, SCREEN_HEIGHT - 74, 184, 70)
  hand(canvas, 'left', 'fist', 'up-right', [94, 222], { size: 28 })
  hand(canvas, 'right', 'fist', 'up-left', [226, 222], { size: 28 })
  return canvas
}

function guitar(strum) {
  const canvas = newFrame()
  const ctx = canvas.getContext('2d')
  polygon(
    ctx,
    [
      [150, 181],
      [239, 151],
      [248, 165],
      [158, 197],
    ],
    { fill: OUTLINE },
  )
  polygon(
    ctx,
    [
      [155, 183],
      [238, 154],
      [244, 164],
      [159, 193],
    ],
    { fill: FILL },
  )
  for (const [x, y] of [
    [182, 174],
    [193, 170],
    [203, 167],
    [213, 163],
    [225, 159],
  ]) {
    line(
      ctx,
      [
        [x, y],
        [x + 4, y + 9],
      ],
      { fill: OUTLINE, width: 2 },
    )
  }
  roundedRectangle(ctx, [232, 149, 264, 166], { radius: 5, fill: FILL, outline: OUTLINE, width: 3 })
  for (const x of [238, 245, 252, 259]) {
    ellipse(ctx, [x - 1, 154, x + 1, 157], { fill: OUTLINE })
  }
  ellipse(ctx, [85, 176, 157, 230], { fill: OUTLINE })
  ellipse(ctx, [125, 169, 178, 217], { fill: OUTLINE })
  ellipse(ctx, [89, 180, 153, 226], { fill: FILL })
  ellipse(ctx, [128, 173, 174, 213], { fill: FILL })
  polygon(
    ctx,
    [
      [130, 182],
      [149, 184],
      [154, 209],
      [136, 221],
    ],
    { fill: FILL },
  )
  ellipse(ctx, [135, 181, 159, 205], { fill: OUTLINE, outline: ACCENT, width: 2 })
  line(
    ctx,
    [
      [107, 197],
      [112, 211],
    ],
    { fill: OUTLINE, width: 5 },
  )
  for (const offset of [0, 4, 8]) {
    line(
      ctx,
      [
        [112, 199 + offset],
        [237, 153 + offset],
      ],
      { fill: ACCENT },
    )
  }
  const [x, y, roll] = [
    [126, 180, 24],
    [130, 190, 2],
    [129, 201, -20],
    [124, 211, -37],
    [129, 201, -5],
    [131, 190, 16],
  ][strum]
  if ([1, 2, 4, 5].includes(strum)) {
    arc(ctx, [122, y - 12, 154, y + 14], -40, 55, { fill: ACCENT, width: 2 })
  }
  const stage = newFrame()
  const draw = stage.getContext('2d')
  draw.imageSmoothingEnabled = false
  draw.drawImage(canvas, 85, 149, 180, 82, 89, 174, 142, 65)
  hand(stage, 'right', 'fist', 'up', [192, 193], { size: 26 })
  hand(
    stage,
    'left',
    'side-open',
    'right',
    [89 + Math.round(((x - 85) * 142) / 180), 174 + Math.round(((y - 149) * 65) / 82)],
    {
      size: 32,
      roll,
    },
  )
  return stage
}

function drinking(lift, pitch, steam) {
  const canvas = newFrame()
  const ctx = canvas.getContext('2d')
  const x = 154 - Math.floor(lift / 7)
  const rimY = 185 - lift
  const rimRadius = 27
  const baseRadius = 24
  const angle = radians(pitch)
  const height = Math.round(41 * Math.cos(angle))
  const baseY = rimY + height
  const rimDepth = Math.max(2, Math.round(rimRadius * Math.abs(Math.sin(angle))))
  const baseDepth = Math.max(2, Math.round(baseRadius * Math.abs(Math.sin(angle))))
  const rim = [x - rimRadius, rimY - rimDepth, x + rimRadius, rimY + rimDepth]
  const base = [x - baseRadius, baseY - baseDepth, x + baseRadius, baseY + baseDepth]

  const handleY = rimY + Math.floor(height / 2)
  const handleHeight = Math.floor((height * 3 + 4 * baseDepth) / 8)
  ellipse(ctx, [x + 20, handleY - handleHeight, x + 51, handleY + handleHeight], { outline: OUTLINE, width: 4 })
  ellipse(ctx, rim, { fill: FILL })
  ellipse(ctx, base, { fill: FILL })
  const sides = [
    [rim[0], rimY],
    [base[0], baseY],
    [base[2], baseY],
    [rim[2], rimY],
  ]
  polygon(ctx, sides, { fill: FILL })
  line(ctx, sides.slice(0, 2), { fill: OUTLINE, width: 3 })
  line(ctx, sides.slice(2, 4), { fill: OUTLINE, width: 3 })

  if (pitch <= 0) {
    ellipse(ctx, rim, { fill: OUTLINE, outline: ACCENT, width: 3 })
    if (rimDepth >= 5) {
      arc(ctx, [rim[0] + 5, rim[1] + 3, rim[2] - 5, rim[3] - 3], 18, 162, { fill: FILL })
    }
    arc(ctx, base, 0, 180, { fill: OUTLINE, width: 3 })
  } else {
    arc(ctx, rim, 180, 360, { fill: ACCENT, width: 3 })
    ellipse(ctx, base, { fill: FILL, outline: OUTLINE, width: 3 })
    if (baseDepth >= 7) {
      ellipse(ctx, [base[0] + 6, base[1] + 5, base[2] - 6, base[3] - 5], { outline: ACCENT })
    }
  }
  hand(canvas, 'right', 'fist', 'left', [x + 48, handleY + 3], { size: 25, roll: -14 })
  if (steam) {
    for (const offset of [4, 14]) {
      line(
        ctx,
        [
          [x + offset, rim[1] - 5 - steam],
          [x + offset - 2, rim[1] - 10 - steam],
          [x + offset + 2, rim[1] - 15 - steam],
          [x + offset + 1, rim[1] - 19 - steam],
        ],
        { fill: ACCENT, width: 2 },
      )
    }
  }
  return canvas
}

function frames() {
  const mug = [
    [0, -20, 1],
    [0, -20, 5],
    [9, -9, 0],
    [20, 22, 0],
    [27, 55, 0],
  ].map((pose) => drinking(...pose))
  return {
    sing: [
      [[0, 0, false], 240],
      [[4, 6, false], 160],
      [[7, 12, false], 160],
      [[4, 3, true], 240],
      [[0, 9, true], 160],
    ].map(([pose, holdMs]) => [singing(...pose), holdMs]),
    'read-book': Array.from({ length: PAGE_COUNT + 1 }, (_, page) => [reading(page), page === 0 ? 2400 : 200]),
    'play-guitar': [160, 80, 80, 160, 80, 80].map((holdMs, strum) => [guitar(strum), holdMs]),
    'drink-mug': [
      [0, 560],
      [1, 400],
      [2, 160],
      [3, 160],
      [4, 720],
      [3, 160],
      [2, 160],
    ].map(([pose, holdMs]) => [mug[pose], holdMs]),
    ...musicAndControls(),
    ...toolsAndProps(),
  }
}

function pixelBounds(width, height, includes) {
  let left = width
  let top = height
  let right = 0
  let bottom = 0
  for (let y = 0; y < height; y++) {
    for (let x = 0; x < width; x++) {
      if (!includes(y * width + x)) continue
      left = Math.min(left, x)
      top = Math.min(top, y)
      right = Math.max(right, x + 1)
      bottom = Math.max(bottom, y + 1)
    }
  }
  if (left < right) return [left, top, right - left, bottom - top]
}

function crop(pixels, [left, top, width, height]) {
  const cropped = new Uint8Array(width * height)
  for (let y = 0; y < height; y++) {
    const start = (top + y) * SCREEN_WIDTH + left
    cropped.set(pixels.subarray(start, start + width), y * width)
  }
  return cropped
}

function packTiles(tiles) {
  const ordered = tiles.toSorted((a, b) => b.height - a.height || b.width - a.width)
  const shelves = []
  let height = 0
  for (const tile of ordered) {
    let shelf = shelves.find((shelf) => shelf.width + tile.width <= ATLAS_MAX_WIDTH)
    if (!shelf) {
      shelf = { y: height, width: 0 }
      shelves.push(shelf)
      height += tile.height
    }
    tile.x = shelf.width
    tile.y = shelf.y
    shelf.width += tile.width
  }
  const width = Math.ceil(Math.max(...shelves.map((shelf) => shelf.width)) / 8) * 8
  const atlas = new Uint8Array(width * height)
  for (const tile of tiles) {
    for (let y = 0; y < tile.height; y++) {
      const start = y * tile.width
      atlas.set(tile.pixels.subarray(start, start + tile.width), (tile.y + y) * width + tile.x)
    }
  }
  return { width, height, pixels: atlas }
}

async function saveMask(atlas, filename, markers) {
  const canvas = newFrame(atlas.width, atlas.height)
  const ctx = canvas.getContext('2d')
  const mask = ctx.createImageData(atlas.width, atlas.height)
  for (let p = 0; p < atlas.pixels.length; p++) {
    if (markers.includes(atlas.pixels[p])) mask.data.fill(255, p * 4, p * 4 + 4)
  }
  ctx.putImageData(mask, 0, 0)
  await writeFile(filename, await canvas.encode('png'))
}

function emitSprites(scenes) {
  const lines = [
    '// Generated by tools/build-prop-atlas.mjs.',
    "import type { HandPropAnimationSpec } from 'stackchan/ui/hand-props'",
    '',
    'export const HAND_PROP_SPRITES = {',
  ]
  for (const {
    name,
    bounds: [x, y, width, height],
    steps,
  } of scenes) {
    const key = /^[a-z][a-z0-9_]*$/.test(name) ? name : `'${name}'`
    const colors = PROP_COLORS[name].map((color) => `'${color}'`).join(', ')
    lines.push(
      `  ${key}: {`,
      `    x: ${x},`,
      `    y: ${y},`,
      `    width: ${width},`,
      `    height: ${height},`,
      `    propColors: [${colors}],`,
      '    steps: [',
    )
    for (const { tile, holdMs, damage } of steps) {
      lines.push(`      { sourceX: ${tile.x}, sourceY: ${tile.y}, holdMs: ${holdMs}, damage: [${damage.join(', ')}] },`)
    }
    lines.push('    ],', '  },')
  }
  lines.push('} satisfies Record<string, HandPropAnimationSpec>', '')
  return lines.join('\n')
}

async function build(animations, directory) {
  const tiles = new Map()
  const scenes = []
  for (const [name, animation] of Object.entries(animations)) {
    const fullFrames = animation.map(([canvas]) => framePixels(canvas))
    const bounds = pixelBounds(SCREEN_WIDTH, SCREEN_HEIGHT, (i) => fullFrames.some((frame) => frame[i] !== 0))
    if (!bounds) throw new Error(`Empty animation: ${name}`)
    const [, , width, height] = bounds
    const sprites = fullFrames.map((frame) => crop(frame, bounds))
    const steps = sprites.map((pixels, index) => {
      const previous = sprites.at(index - 1)
      const damage = pixelBounds(width, height, (i) => pixels[i] !== previous[i])
      if (!damage) throw new Error(`Identical consecutive sprites for ${name} at step ${index}`)
      const key = `${width}x${height}:${Buffer.from(pixels).toString('base64')}`
      if (!tiles.has(key)) tiles.set(key, { width, height, pixels })
      return { tile: tiles.get(key), holdMs: animation[index][1], damage }
    })
    scenes.push({ name, bounds, steps })
  }

  const atlas = packTiles([...tiles.values()])
  const assets = join(directory, 'assets')
  await mkdir(assets, { recursive: true })
  const layers = [
    ['outer-mask', [1, 2]],
    ['inner-mask', [2]],
    ['color-outline', [3]],
    ['color-fill', [4]],
    ['color-accent', [5]],
  ]
  await Promise.all(layers.map(([name, markers]) => saveMask(atlas, join(assets, `hand-props-${name}.png`), markers)))
  await writeFile(join(directory, 'sprites.ts'), emitSprites(scenes))
}

const { values } = parseArgs({ options: { 'output-directory': { type: 'string', default: fileURLToPath(MOD) } } })
await build(frames(), values['output-directory'])
