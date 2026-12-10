import { Outline } from 'commodetto/outline'
import type { FaceSkinPalette } from 'face-skin'
import { DEFAULT_FACE_PRIMARY_COLOR, Emotion, type FaceEyeKey, type FaceState, toPiuColorNumber } from 'face-state'
import { getStrokeSkin, rememberCachedValue } from 'parts/shape-utils'
import type { Skin as PiuSkin } from 'piu/MC'
import type { Shape as PiuShape } from 'piu/shape'
import { defineShapeTemplate } from 'template'

export type CatEarOptions = {
  cx: number
  cy: number
  side: FaceEyeKey
  halfWidth?: number
  height?: number
  lean?: number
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

let catEarOutlineCache: Map<string, Outline> | null = null

function earDroop(emotion: FaceState['emotion']): number {
  if (emotion === Emotion.ANGRY) return 0.3
  if (emotion === Emotion.SAD) return 0.45
  if (emotion === Emotion.SLEEPY) return 0.5
  return 0
}

function getCatEarStrokeOutline(
  cx: number,
  cy: number,
  lean: number,
  halfWidth: number,
  height: number,
  stroke: number,
  emotion: FaceState['emotion'],
): Outline {
  if (!catEarOutlineCache) catEarOutlineCache = new Map()
  const key = `${cx}:${cy}:${lean}:${halfWidth}:${height}:${stroke}:${emotion}`
  const cached = catEarOutlineCache.get(key)
  if (cached) return cached

  const droop = earDroop(emotion)
  const h = height * (1 - droop)
  const tipX = cx + lean
  const tipY = cy - h

  const path = new Outline.CanvasPath()
  path.moveTo(cx - halfWidth, cy)
  path.lineTo(tipX, tipY)
  path.lineTo(cx + halfWidth, cy)

  const outline = Outline.stroke(path, stroke)
  return rememberCachedValue(catEarOutlineCache, key, outline)
}

export const CatEar = defineShapeTemplate((opts: CatEarOptions) => {
  const {
    cx,
    cy,
    side,
    halfWidth = 11,
    height = 24,
    lean = 3,
    stroke = 3,
    canvasWidth = 200,
    canvasHeight = 120,
  } = opts
  const leanSign = side === 'left' ? -1 : 1
  const tipLean = lean * leanSign

  return {
    left: 0,
    top: 0,
    width: canvasWidth,
    height: canvasHeight,
    skin: getStrokeSkin(DEFAULT_FACE_PRIMARY_COLOR),
    Behavior: class extends Behavior {
      #lastEmotion: FaceState['emotion'] | null = null
      #palette: FaceSkinPalette | null = null
      #primary = DEFAULT_FACE_PRIMARY_COLOR

      onCreate(shape: PositionedShape) {
        this.#updatePath(shape, Emotion.NEUTRAL)
      }

      onFaceSkin(shape: PositionedShape, palette: FaceSkinPalette) {
        this.#palette = palette
        shape.skin = palette.primary
      }

      onFaceState(shape: PositionedShape, face: FaceState) {
        if (!this.#palette) {
          const primary = toPiuColorNumber(face.theme.primary)
          if (primary !== this.#primary) {
            this.#primary = primary
            shape.skin = getStrokeSkin(primary)
          }
        }

        if (face.emotion === this.#lastEmotion) return
        this.#updatePath(shape, face.emotion)
      }

      #updatePath(shape: PositionedShape, emotion: FaceState['emotion']) {
        this.#lastEmotion = emotion
        shape.strokeOutline = getCatEarStrokeOutline(cx, cy, tipLean, halfWidth, height, stroke, emotion)
        shape.fillOutline = undefined
      }
    },
  }
})
