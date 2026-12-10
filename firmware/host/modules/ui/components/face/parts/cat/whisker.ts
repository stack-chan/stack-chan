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
  canvasWidth?: number
  canvasHeight?: number
}

type PositionedShape = Omit<PiuShape, 'fillOutline' | 'strokeOutline'> & {
  skin?: PiuSkin
  state?: number
  fillOutline?: Outline
  strokeOutline?: Outline
}

const STROKE = 2
let catWhiskerOutlineCache: Map<string, Outline> | null = null

function getCatWhiskerStrokeOutline(cx: number, cy: number, direction: number, length: number): Outline {
  if (!catWhiskerOutlineCache) catWhiskerOutlineCache = new Map()
  const key = `${cx}:${cy}:${direction}:${length}`
  const cached = catWhiskerOutlineCache.get(key)
  if (cached) return cached

  const baseX = cx + direction * 14
  const tipX = cx + direction * (14 + length)
  const path = new Outline.CanvasPath()
  path.moveTo(baseX, cy - 6)
  path.lineTo(tipX, cy - 14)
  path.moveTo(baseX, cy)
  path.lineTo(tipX - direction * 4, cy)
  path.moveTo(baseX, cy + 6)
  path.lineTo(tipX, cy + 12)

  const outline = Outline.stroke(path, STROKE)
  return rememberCachedValue(catWhiskerOutlineCache, key, outline)
}

export const CatWhisker = defineShapeTemplate((opts: CatWhiskerOptions) => {
  const { cx, cy, side, length = 44, canvasWidth = 200, canvasHeight = 120 } = opts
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
        shape.strokeOutline = getCatWhiskerStrokeOutline(cx, cy, direction, length)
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
