import { Outline } from 'commodetto/outline'
import type { FaceSkinPalette } from 'face-skin'
import { DEFAULT_FACE_PRIMARY_COLOR, type FaceState, toPiuColorNumber } from 'face-state'
import { getFillStrokeSkin, rememberCachedValue } from 'parts/shape-utils'
import type { Skin as PiuSkin } from 'piu/MC'
import type { Shape as PiuShape } from 'piu/shape'
import { defineShapeTemplate } from 'template'

export type CatNoseOptions = {
  cx: number
  cy: number
  width?: number
  height?: number
  canvasWidth?: number
  canvasHeight?: number
}

type PositionedShape = Omit<PiuShape, 'fillOutline' | 'strokeOutline'> & {
  skin?: PiuSkin
  state?: number
  fillOutline?: Outline
  strokeOutline?: Outline
}

let catNoseOutlineCache: Map<string, Outline> | null = null

function getCatNoseFillOutline(cx: number, cy: number, width: number, height: number): Outline {
  if (!catNoseOutlineCache) catNoseOutlineCache = new Map()
  const key = `${cx}:${cy}:${width}:${height}`
  const cached = catNoseOutlineCache.get(key)
  if (cached) return cached

  const half = width / 2
  const path = new Outline.CanvasPath()
  path.moveTo(cx - half, cy - height * 0.25)
  path.quadraticCurveTo(cx, cy - height * 0.5, cx + half, cy - height * 0.25)
  path.quadraticCurveTo(cx + half * 0.35, cy + height * 0.45, cx, cy + height * 0.55)
  path.quadraticCurveTo(cx - half * 0.35, cy + height * 0.45, cx - half, cy - height * 0.25)
  path.closePath()

  const outline = Outline.fill(path)
  return rememberCachedValue(catNoseOutlineCache, key, outline)
}

export const CatNose = defineShapeTemplate((opts: CatNoseOptions) => {
  const { cx, cy, width = 14, height = 12, canvasWidth = 200, canvasHeight = 120 } = opts

  return {
    left: 0,
    top: 0,
    width: canvasWidth,
    height: canvasHeight,
    skin: getFillStrokeSkin(DEFAULT_FACE_PRIMARY_COLOR),
    Behavior: class extends Behavior {
      #palette: FaceSkinPalette | null = null
      #primary = DEFAULT_FACE_PRIMARY_COLOR

      onCreate(shape: PositionedShape) {
        shape.fillOutline = getCatNoseFillOutline(cx, cy, width, height)
        shape.strokeOutline = undefined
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
        shape.skin = getFillStrokeSkin(primary)
      }
    },
  }
})
