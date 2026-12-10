import { Outline } from 'commodetto/outline'
import type { FaceSkinPalette } from 'face-skin'
import { DEFAULT_FACE_PRIMARY_COLOR, Emotion, type FaceEyeKey, type FaceState, toPiuColorNumber } from 'face-state'
import { getFillStrokeSkin, rememberCachedValue } from 'parts/shape-utils'
import type { Skin as PiuSkin } from 'piu/MC'
import type { Shape as PiuShape } from 'piu/shape'
import { defineShapeTemplate } from 'template'

export type CatEarOptions = {
  cx: number
  cy: number
  side: FaceEyeKey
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

let catEarOutlineCache: Map<string, Outline> | null = null

function earDroop(emotion: FaceState['emotion']): number {
  if (emotion === Emotion.ANGRY) return 0.4
  if (emotion === Emotion.SAD || emotion === Emotion.SLEEPY) return 0.3
  return 0
}

function getCatEarFillOutline(
  cx: number,
  cy: number,
  direction: number,
  width: number,
  height: number,
  emotion: FaceState['emotion'],
): Outline {
  if (!catEarOutlineCache) catEarOutlineCache = new Map()
  const key = `${cx}:${cy}:${direction}:${width}:${height}:${emotion}`
  const cached = catEarOutlineCache.get(key)
  if (cached) return cached

  const droop = earDroop(emotion)
  const baseY = cy + height * 0.55
  const innerX = cx - direction * width * 0.32
  const outerX = cx + direction * width * 0.5
  const tipX = cx + direction * width * (0.08 + droop * 0.5)
  const tipY = cy - height * (1 - droop)

  const path = new Outline.CanvasPath()
  path.moveTo(innerX, baseY)
  path.quadraticCurveTo(cx - direction * width * 0.24, cy - height * 0.4, tipX, tipY)
  path.quadraticCurveTo(cx + direction * width * 0.4, cy - height * 0.3, outerX, baseY)
  path.quadraticCurveTo(cx, baseY + 4, innerX, baseY)
  path.closePath()

  const outline = Outline.fill(path)
  return rememberCachedValue(catEarOutlineCache, key, outline)
}

export const CatEar = defineShapeTemplate((opts: CatEarOptions) => {
  const { cx, cy, side, width = 30, height = 30, canvasWidth = 200, canvasHeight = 120 } = opts
  const direction = side === 'left' ? -1 : 1

  return {
    left: 0,
    top: 0,
    width: canvasWidth,
    height: canvasHeight,
    skin: getFillStrokeSkin(DEFAULT_FACE_PRIMARY_COLOR),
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
            shape.skin = getFillStrokeSkin(primary)
          }
        }

        const emotion = face.emotion
        if (emotion === this.#lastEmotion) return
        this.#updatePath(shape, emotion)
      }

      #updatePath(shape: PositionedShape, emotion: FaceState['emotion']) {
        this.#lastEmotion = emotion
        shape.fillOutline = getCatEarFillOutline(cx, cy, direction, width, height, emotion)
        shape.strokeOutline = undefined
      }
    },
  }
})
