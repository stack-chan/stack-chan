// Atlas coordinates, palette, and step durations from the hand_props demo at 7657000e.
const handPropSprites = {
  sing: {
    x: 169,
    y: 116,
    width: 65,
    height: 98,
    propColors: [0x6681a8, 0x313a59, 0xfc83bf],
    steps: [
      { sourceX: 0, sourceY: 0, holdMs: 240 },
      { sourceX: 65, sourceY: 0, holdMs: 160 },
      { sourceX: 130, sourceY: 0, holdMs: 160 },
      { sourceX: 195, sourceY: 0, holdMs: 240 },
      { sourceX: 260, sourceY: 0, holdMs: 160 },
    ],
  },
  'read-book': {
    x: 80,
    y: 170,
    width: 160,
    height: 66,
    propColors: [0xad625b, 0xeb8a62, 0xffe4af],
    steps: [
      { sourceX: 92, sourceY: 335, holdMs: 2400 },
      { sourceX: 252, sourceY: 335, holdMs: 200 },
      { sourceX: 412, sourceY: 335, holdMs: 200 },
      { sourceX: 572, sourceY: 335, holdMs: 200 },
      { sourceX: 732, sourceY: 335, holdMs: 200 },
      { sourceX: 0, sourceY: 402, holdMs: 200 },
    ],
  },
  'play-guitar': {
    x: 89,
    y: 174,
    width: 142,
    height: 65,
    propColors: [0x963e3d, 0xf2a448, 0xffddb0],
    steps: [
      { sourceX: 160, sourceY: 402, holdMs: 160 },
      { sourceX: 302, sourceY: 402, holdMs: 80 },
      { sourceX: 444, sourceY: 402, holdMs: 80 },
      { sourceX: 586, sourceY: 402, holdMs: 160 },
      { sourceX: 728, sourceY: 402, holdMs: 80 },
      { sourceX: 870, sourceY: 402, holdMs: 80 },
    ],
  },
  'drink-mug': {
    x: 123,
    y: 136,
    width: 93,
    height: 97,
    propColors: [0x227f82, 0x53c6ae, 0xcff9e7],
    steps: [
      { sourceX: 325, sourceY: 0, holdMs: 560 },
      { sourceX: 418, sourceY: 0, holdMs: 400 },
      { sourceX: 511, sourceY: 0, holdMs: 160 },
      { sourceX: 604, sourceY: 0, holdMs: 160 },
      { sourceX: 697, sourceY: 0, holdMs: 720 },
      { sourceX: 604, sourceY: 0, holdMs: 160 },
      { sourceX: 511, sourceY: 0, holdMs: 160 },
    ],
  },
  'play-bongos': {
    x: 93,
    y: 163,
    width: 130,
    height: 70,
    propColors: [0x8b4548, 0xcb764b, 0xffda8b],
    steps: [
      { sourceX: 143, sourceY: 261, holdMs: 160 },
      { sourceX: 273, sourceY: 261, holdMs: 120 },
      { sourceX: 403, sourceY: 261, holdMs: 160 },
      { sourceX: 533, sourceY: 261, holdMs: 120 },
    ],
  },
  'scratch-record': {
    x: 88,
    y: 177,
    width: 153,
    height: 58,
    propColors: [0x7a5ec2, 0x39315b, 0x6ee0d8],
    steps: [
      { sourceX: 0, sourceY: 532, holdMs: 160 },
      { sourceX: 153, sourceY: 532, holdMs: 120 },
      { sourceX: 306, sourceY: 532, holdMs: 200 },
      { sourceX: 459, sourceY: 532, holdMs: 120 },
    ],
  },
  'type-keyboard': {
    x: 89,
    y: 161,
    width: 143,
    height: 74,
    propColors: [0x445d9a, 0x86b5db, 0xf4d782],
    steps: [
      { sourceX: 518, sourceY: 183, holdMs: 120 },
      { sourceX: 661, sourceY: 183, holdMs: 120 },
      { sourceX: 804, sourceY: 183, holdMs: 120 },
      { sourceX: 0, sourceY: 261, holdMs: 120 },
    ],
  },
  'pilot-joysticks': {
    x: 101,
    y: 171,
    width: 119,
    height: 64,
    propColors: [0x655292, 0xa89adf, 0xed896f],
    steps: [
      { sourceX: 892, sourceY: 335, holdMs: 280 },
      { sourceX: 0, sourceY: 468, holdMs: 200 },
      { sourceX: 119, sourceY: 468, holdMs: 280 },
      { sourceX: 238, sourceY: 468, holdMs: 200 },
    ],
  },
  'turn-wheel': {
    x: 114,
    y: 166,
    width: 92,
    height: 67,
    propColors: [0x797d98, 0x465170, 0xf6be69],
    steps: [
      { sourceX: 663, sourceY: 261, holdMs: 280 },
      { sourceX: 755, sourceY: 261, holdMs: 120 },
      { sourceX: 847, sourceY: 261, holdMs: 280 },
      { sourceX: 0, sourceY: 335, holdMs: 120 },
    ],
  },
  'take-photo': {
    x: 102,
    y: 142,
    width: 112,
    height: 78,
    propColors: [0x6b627f, 0xaa80d4, 0xffd56a],
    steps: [
      { sourceX: 699, sourceY: 98, holdMs: 520 },
      { sourceX: 811, sourceY: 98, holdMs: 160 },
      { sourceX: 0, sourceY: 183, holdMs: 120 },
      { sourceX: 112, sourceY: 183, holdMs: 360 },
    ],
  },
  'whisk-bowl': {
    x: 96,
    y: 149,
    width: 118,
    height: 85,
    propColors: [0x4a7f91, 0x75c8c6, 0xfaf0bc],
    steps: [
      { sourceX: 790, sourceY: 0, holdMs: 120 },
      { sourceX: 0, sourceY: 98, holdMs: 120 },
      { sourceX: 118, sourceY: 98, holdMs: 120 },
      { sourceX: 236, sourceY: 98, holdMs: 120 },
    ],
  },
  'paint-brush': {
    x: 105,
    y: 157,
    width: 115,
    height: 80,
    propColors: [0x786391, 0xf3dab3, 0xd8517c],
    steps: [
      { sourceX: 908, sourceY: 0, holdMs: 320 },
      { sourceX: 354, sourceY: 98, holdMs: 160 },
      { sourceX: 469, sourceY: 98, holdMs: 160 },
      { sourceX: 584, sourceY: 98, holdMs: 520 },
    ],
  },
  'water-plant': {
    x: 80,
    y: 177,
    width: 148,
    height: 60,
    propColors: [0xa56449, 0x63b765, 0x68c8ed],
    steps: [
      { sourceX: 357, sourceY: 468, holdMs: 480 },
      { sourceX: 505, sourceY: 468, holdMs: 160 },
      { sourceX: 653, sourceY: 468, holdMs: 320 },
      { sourceX: 801, sourceY: 468, holdMs: 240 },
    ],
  },
  'use-magnifier': {
    x: 113,
    y: 160,
    width: 98,
    height: 76,
    propColors: [0x62839d, 0xebdabb, 0x63c78c],
    steps: [
      { sourceX: 923, sourceY: 98, holdMs: 400 },
      { sourceX: 224, sourceY: 183, holdMs: 160 },
      { sourceX: 322, sourceY: 183, holdMs: 560 },
      { sourceX: 420, sourceY: 183, holdMs: 200 },
    ],
  },
} as const

const textures = [
  'hand-props-color-outline.png',
  'hand-props-color-fill.png',
  'hand-props-color-accent.png',
  'hand-props-outer-mask.png',
  'hand-props-inner-mask.png',
] as const

export type Gesture = keyof typeof handPropSprites
export const gestures = Object.keys(handPropSprites) as Gesture[]

export function isGesture(value: unknown): value is Gesture {
  return typeof value === 'string' && Object.hasOwn(handPropSprites, value)
}

function makeGestureFrames(name: Gesture) {
  const { x, y, width, height, steps, propColors } = handPropSprites[name]
  const colors = [...propColors, 'primary', 'secondary'] as const
  let offsetMs = 0
  return steps.map(({ sourceX, sourceY, holdMs }) => {
    const layers = textures.map((texture, index) => ({ texture, sourceX, sourceY, color: colors[index] }))
    const step = { offsetMs, object: { x, y, width, height, layers } }
    offsetMs += holdMs
    return step
  })
}

const gestureFrames = new Map<Gesture, readonly GestureFrame[]>()
type GestureFrame = ReturnType<typeof makeGestureFrames>[number]
export type GestureObject = GestureFrame['object']

export function framesForGesture(name: Gesture): readonly GestureFrame[] {
  const cached = gestureFrames.get(name)
  if (cached) return cached
  const frames = makeGestureFrames(name)
  gestureFrames.set(name, frames)
  return frames
}
