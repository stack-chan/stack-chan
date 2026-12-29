import type { Emotion as EmotionValue } from 'face-state'

export type ImageAvatarSpriteSheet = {
  texture: string
  frameWidth: number
  frameHeight: number
  frameCount: number
}

export type ImageAvatarStaticSprite = {
  texture: string
  color?: string
  x: number
  y: number
  width: number
  height: number
}

export type ImageAvatarEyeSprite = ImageAvatarStaticSprite & {
  blinkFrames: ImageAvatarSpriteSheet
}

export type ImageAvatarMouthSprite = ImageAvatarStaticSprite & {
  frames: ImageAvatarSpriteSheet
}

export type ImageAvatarExpression = {
  head: ImageAvatarStaticSprite
  eyes: {
    left: ImageAvatarEyeSprite
    right: ImageAvatarEyeSprite
  }
  mouth: ImageAvatarMouthSprite
  hands: {
    left: ImageAvatarStaticSprite
    right: ImageAvatarStaticSprite
  }
}

export type ImageAvatarPack = {
  id: string
  displayName: string
  width: number
  height: number
  defaultExpression: string
  emotionMap: Partial<Record<EmotionValue, string>>
  expressions: Record<string, ImageAvatarExpression>
}

const EXPRESSIONS = ['normal', 'happy', 'sad', 'angry'] as const
type DemoExpressionName = (typeof EXPRESSIONS)[number]
const ImageAvatarEmotion = Object.freeze({
  NEUTRAL: 0 as EmotionValue,
  ANGRY: 1 as EmotionValue,
  SAD: 2 as EmotionValue,
  HAPPY: 3 as EmotionValue,
  SLEEPY: 4 as EmotionValue,
  COLD: 6 as EmotionValue,
  HOT: 7 as EmotionValue,
})

const DEMO_COLORS: Record<DemoExpressionName, { head: string; eye: string; mouth: string; hand: string }> = {
  normal: { head: '#ffe18e', eye: '#2a3757', mouth: '#96444e', hand: '#ff9a3d' },
  happy: { head: '#ffd97e', eye: '#24384c', mouth: '#dc506e', hand: '#ff8a2a' },
  sad: { head: '#b8dcff', eye: '#264876', mouth: '#485b87', hand: '#6faee6' },
  angry: { head: '#ffa882', eye: '#5c2a2a', mouth: '#78242d', hand: '#f0603d' },
}

const DEMO_MASKS = {
  normal: ['eye-left-normal', 'eye-left-normal', 'mouth-normal', 'hand-left-normal', 'hand-right-normal'],
  happy: ['eye-left-happy', 'eye-left-happy', 'mouth-normal', 'hand-left-happy', 'hand-right-happy'],
  sad: ['eye-left-sad', 'eye-left-normal', 'mouth-sad', 'hand-left-normal', 'hand-right-normal'],
  angry: ['eye-left-normal', 'eye-left-normal', 'mouth-angry', 'hand-left-normal', 'hand-right-normal'],
} as const

function demoTexture(mask: string): string {
  return `stackchan-demo-${mask}.png`
}

function demoExpression(expression: DemoExpressionName): ImageAvatarExpression {
  const colors = DEMO_COLORS[expression]
  const [leftEye, rightEye, mouth, leftHand, rightHand] = DEMO_MASKS[expression]
  return {
    head: {
      texture: demoTexture('head-normal'),
      color: colors.head,
      x: 0,
      y: 0,
      width: 200,
      height: 120,
    },
    eyes: {
      left: {
        texture: demoTexture(leftEye),
        color: colors.eye,
        x: 44,
        y: 36,
        width: 28,
        height: 28,
        blinkFrames: {
          texture: demoTexture(leftEye),
          frameWidth: 28,
          frameHeight: 28,
          frameCount: 4,
        },
      },
      right: {
        texture: demoTexture(rightEye),
        color: colors.eye,
        x: 128,
        y: 36,
        width: 28,
        height: 28,
        blinkFrames: {
          texture: demoTexture(rightEye),
          frameWidth: 28,
          frameHeight: 28,
          frameCount: 4,
        },
      },
    },
    mouth: {
      texture: demoTexture(mouth),
      color: colors.mouth,
      x: 60,
      y: 70,
      width: 80,
      height: 32,
      frames: {
        texture: demoTexture(mouth),
        frameWidth: 80,
        frameHeight: 32,
        frameCount: 4,
      },
    },
    hands: {
      left: {
        texture: demoTexture(leftHand),
        color: colors.hand,
        x: -8,
        y: 80,
        width: 42,
        height: 36,
      },
      right: {
        texture: demoTexture(rightHand),
        color: colors.hand,
        x: 166,
        y: 80,
        width: 42,
        height: 36,
      },
    },
  }
}

export const STACKCHAN_DEMO_IMAGE_AVATAR_PACK: ImageAvatarPack = {
  id: 'stackchan-demo',
  displayName: 'Stack-chan demo sprite avatar',
  width: 200,
  height: 120,
  defaultExpression: 'normal',
  emotionMap: {
    [ImageAvatarEmotion.NEUTRAL]: 'normal',
    [ImageAvatarEmotion.HAPPY]: 'happy',
    [ImageAvatarEmotion.SAD]: 'sad',
    [ImageAvatarEmotion.ANGRY]: 'angry',
    [ImageAvatarEmotion.SLEEPY]: 'sad',
    [ImageAvatarEmotion.HOT]: 'happy',
    [ImageAvatarEmotion.COLD]: 'sad',
  },
  expressions: {
    normal: demoExpression('normal'),
    happy: demoExpression('happy'),
    sad: demoExpression('sad'),
    angry: demoExpression('angry'),
  },
}

export const IMAGE_AVATAR_PACKS: Record<string, ImageAvatarPack> = Object.create(null)
IMAGE_AVATAR_PACKS[STACKCHAN_DEMO_IMAGE_AVATAR_PACK.id] = STACKCHAN_DEMO_IMAGE_AVATAR_PACK

export function registerImageAvatarPack(pack: ImageAvatarPack): ImageAvatarPack {
  if (!pack.id) {
    throw new Error('ImageAvatarPack.id is required')
  }
  IMAGE_AVATAR_PACKS[pack.id] = pack
  return pack
}

export function registerImageAvatarPacks(packs: Record<string, ImageAvatarPack>): void {
  for (const id in packs) {
    registerImageAvatarPack(packs[id])
  }
}

export function getImageAvatarPack(id: string | undefined): ImageAvatarPack {
  return IMAGE_AVATAR_PACKS[id ?? STACKCHAN_DEMO_IMAGE_AVATAR_PACK.id] ?? STACKCHAN_DEMO_IMAGE_AVATAR_PACK
}
