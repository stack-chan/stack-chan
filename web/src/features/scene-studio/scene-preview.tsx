import { type CSSProperties } from 'react'

import {
  HAND_SPRITE_ATLAS_HEIGHT,
  HAND_SPRITE_ATLAS_WIDTH,
  HAND_SPRITE_CELL_SIZE,
  handRotationUnits,
  handSpriteColumnFromRotationUnits,
  handSpriteRow,
  type Handedness,
  type HandState,
} from '../../../../firmware/host/modules/ui/components/hands/hand-sprites'
import type { Keyframe, timelineFor } from './model'

type Frame = ReturnType<typeof timelineFor>['cues'][number]['frame']

const handOuterMask = new URL(
  '../../../../firmware/host/modules/ui/components/hands/assets/hands-outer-mask.png',
  import.meta.url
).href
const handInnerMask = new URL(
  '../../../../firmware/host/modules/ui/components/hands/assets/hands-inner-mask.png',
  import.meta.url
).href
const effectMask = new URL('../../../../firmware/host/modules/ui/assets/images/emoticon.png', import.meta.url).href

const width = 320
const height = 240

function screenBounds(x: number, y: number, spriteWidth: number, spriteHeight: number): CSSProperties {
  return {
    left: `${(x / width) * 100}%`,
    top: `${(y / height) * 100}%`,
    width: `${(spriteWidth / width) * 100}%`,
    height: `${(spriteHeight / height) * 100}%`,
  }
}

function atlasMask(
  url: string,
  atlasWidth: number,
  atlasHeight: number,
  x: number,
  y: number,
  spriteWidth: number,
  spriteHeight: number
): CSSProperties {
  return {
    maskImage: `url("${url}")`,
    maskSize: `${(atlasWidth / spriteWidth) * 100}% ${(atlasHeight / spriteHeight) * 100}%`,
    maskPosition: `${(x / (atlasWidth - spriteWidth)) * 100}% ${(y / (atlasHeight - spriteHeight)) * 100}%`,
    maskRepeat: 'no-repeat',
  }
}

function HandSprite({ handedness, hand }: { handedness: Handedness; hand: HandState }) {
  const { position, rotation } = hand.pose
  const cell = HAND_SPRITE_CELL_SIZE
  const x = handSpriteColumnFromRotationUnits(handRotationUnits(rotation.r)) * cell
  const y = handSpriteRow(handedness, hand.shape) * cell
  return (
    <div className="scene-studio-sprite" style={screenBounds(position.x - cell / 2, position.y - cell / 2, cell, cell)}>
      <span
        className="scene-studio-sprite-outer"
        style={atlasMask(handOuterMask, HAND_SPRITE_ATLAS_WIDTH, HAND_SPRITE_ATLAS_HEIGHT, x, y, cell, cell)}
      />
      <span
        className="scene-studio-sprite-inner"
        style={atlasMask(handInnerMask, HAND_SPRITE_ATLAS_WIDTH, HAND_SPRITE_ATLAS_HEIGHT, x, y, cell, cell)}
      />
    </div>
  )
}

// Still frames in the firmware's effect atlas for the two supported overlays.
const effects = {
  thinking: { x: 116, y: 80, width: 28, height: 32, color: '#ffd36d' },
  idea: { x: 34, y: 112, width: 34, height: 36, color: '#ffd76a' },
}

export function ScenePreview({
  cue,
  frame,
  label,
}: {
  cue: Keyframe | undefined
  frame: Frame | undefined
  label: string
}) {
  const effect = cue?.effect ? effects[cue.effect] : null
  const object = frame?.object
  const hands = frame?.hands
  return (
    <div className="scene-studio-stage">
      <div className="scene-studio-monitor">
        <div
          className="scene-studio-screen"
          role="img"
          aria-label={label}
          data-scene-preview=""
          data-expression={cue?.expression ?? 'NEUTRAL'}
          data-hands={cue?.hands ?? 'none'}
          data-prop={cue?.prop ?? 'none'}
          data-effect={cue?.effect ?? ''}
        >
          <span className="scene-studio-eye scene-studio-eye-left" />
          <span className="scene-studio-eye scene-studio-eye-right" />
          <span className="scene-studio-mouth" />
          {effect && (
            <span
              className="scene-studio-sprite"
              style={{
                ...screenBounds(44 - effect.width / 2, 36 - effect.height / 2, effect.width, effect.height),
                ...atlasMask(effectMask, 160, 152, effect.x, effect.y, effect.width, effect.height),
                backgroundColor: effect.color,
              }}
            />
          )}
          {hands?.left && <HandSprite handedness="left" hand={hands.left} />}
          {hands?.right && <HandSprite handedness="right" hand={hands.right} />}
          {object && (
            <div
              className="scene-studio-book"
              style={{
                ...screenBounds(object.x, object.y, object.width, object.height),
                backgroundColor: `#${object.color.toString(16).padStart(6, '0')}`,
              }}
            />
          )}
        </div>
        <span className="scene-studio-monitor-light" />
      </div>
    </div>
  )
}
