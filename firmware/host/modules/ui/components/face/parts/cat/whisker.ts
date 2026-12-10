import { Outline } from 'commodetto/outline'
import type { FaceSkinPalette } from 'face-skin'
import { DEFAULT_FACE_PRIMARY_COLOR, type FaceEyeKey, type FaceState, toPiuColorNumber } from 'face-state'
import { getStrokeSkin, rememberCachedValue } from 'parts/shape-utils'
import type { Skin as PiuSkin } from 'piu/MC'
import type { Shape as PiuShape } from 'piu/shape'
import { defineShapeTemplate } from 'template'

export type CatWhiskerOptions = {
  cx: number
  cy: number
  side: FaceEyeKey
  length?: number
  baseOffset?: number
  spread?: number
  stroke?: number
  canvasWidth?: number
  canvasHeight?: number
}

type PositionedShape = Omit<PiuShape, 'fillOutline' | 'strokeOutline'> & {
  skin?: PiuSkin
  state?: number
  fillOutline?: Outline
  strokeOutline?: Outline
}

let catWhiskerOutlineCache: Map<string, Outline> | null = null

function getCatWhiskerStrokeOutline(
  cx: number,
  cy: number,
  direction: number,
  baseOffset: number,
  length: number,
  spread: number,
  stroke: number,
): Outline {
  if (!catWhiskerOutlineCache) catWhiskerOutlineCache = new Map()
  const key = `${cx}:${cy}:${direction}:${baseOffset}:${length}:${spread}:${stroke}`
  const cached = catWhiskerOutlineCache.get(key)
  if (cached) return cached

  const baseX = cx + direction * baseOffset
  const tipX = cx + direction * (baseOffset + length)

  const path = new Outline.CanvasPath()
  path.moveTo(baseX, cy - spread)
  path.lineTo(tipX, cy - spread * 2)
  path.moveTo(baseX, cy)
  path.lineTo(tipX - direction * spread, cy)
  path.moveTo(baseX, cy + spread)
  path.lineTo(tipX, cy + spread * 2)

  const outline = Outline.stroke(path, stroke)
  return rememberCachedValue(catWhiskerOutlineCache, key, outline)
}

export const CatWhisker = defineShapeTemplate((opts: CatWhiskerOptions) => {
  const {
    cx,
    cy,
    side,
    length = 20,
    baseOffset = 10,
    spread = 4,
    stroke = 2,
    canvasWidth = 200,
    canvasHeight = 120,
  } = opts
  const direction = side === 'left' ? -1 : 1

  return {
    left: 0,
    top: 0,
    width: canvasWidth,
    height: canvasHeight,
    skin: getStrokeSkin(DEFAULT_FACE_PRIMARY_COLOR),
    Behavior: class extends Behavior {
      #palette: FaceSkinPalette | null = null
      #primary = DEFAULT_FACE_PRIMARY_COLOR

      onCreate(shape: PositionedShape) {
        shape.strokeOutline = getCatWhiskerStrokeOutline(cx, cy, direction, baseOffset, length, spread, stroke)
        shape.fillOutline = undefined
      }

      onFaceSkin(shape: PositionedShape, palette: FaceSkinPalette) {
        this.#palette = palette
        shape.skin = palette.primary
      }

      onFaceState(shape: PositionedShape, face: FaceState) {
        if (this.#palette) return
        const primary = toPiuColorNumber(face.theme.primary)
        if (primary === this.#primary) return
        this.#primary = primary
        shape.skin = getStrokeSkin(primary)
      }
    },
  }
})
