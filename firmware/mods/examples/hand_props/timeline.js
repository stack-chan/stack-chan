import { HAND_PROP_SPRITES } from 'hand-prop-sprites'

const textures = ['color-outline', 'color-fill', 'color-accent', 'outer-mask', 'inner-mask'].map(
  (name) => `hand-props-${name}.png`,
)

export const gestures = Object.keys(HAND_PROP_SPRITES)

export function handPropTimeline(name) {
  const { x, y, width, height, steps, propColors } = HAND_PROP_SPRITES[name]
  const colors = [...propColors, 'primary', 'secondary']
  let durationMs = 0
  const cues = steps.map(({ sourceX, sourceY, holdMs }) => {
    const atMs = durationMs
    durationMs += holdMs
    const layers = textures.map((texture, index) => ({ texture, sourceX, sourceY, color: colors[index] }))
    return { atMs, frame: { object: { x, y, width, height, layers } } }
  })
  return { durationMs, cues }
}
