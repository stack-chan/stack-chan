import { useId, useRef, useState } from 'react'

import { useI18n } from '@/app/i18n-provider'
import { Button } from '@/components/ui/button'
import {
  handRotationUnits,
  handSpriteColumnFromRotationUnits,
} from '../../../../firmware/host/modules/ui/components/hands/hand-sprites'
import {
  handNames,
  handShapes,
  handsForPreset,
  isGesture,
  poseLimits,
  type HandPairState,
  type HandPreset,
  type HandState,
  type NeckPose,
  type Values,
} from './model'

export const handLabels = {
  none: 'なし',
  book: '本を持つ',
  think: '考えるポーズ',
  point: '指を立てる',
  open: '両手を開く',
  fist: '右手を握る',
  peace: '右手でピース',
  'side-open': '右手を横向きに開く',
  'scene-think': '考えるポーズ（Scene MOD）',
  'scene-open': '右手とオレンジの四角（Scene MOD）',
  sing: 'マイクで歌う',
  'read-book': '本を読んでページをめくる',
  'play-guitar': 'ギターを弾く',
  'drink-mug': 'マグカップで飲む',
  'play-bongos': 'ボンゴを叩く',
  'scratch-record': 'レコードをスクラッチする',
  'type-keyboard': 'キーボードを打つ',
  'pilot-joysticks': 'ジョイスティックで操縦する',
  'turn-wheel': 'ハンドルを回す',
  'take-photo': 'カメラで撮る',
  'whisk-bowl': 'ボウルで泡立てる',
  'paint-brush': '筆で絵を描く',
  'water-plant': '植木に水をやる',
  'use-magnifier': '虫眼鏡で見る',
} satisfies Record<HandPreset, string>

const shapes = {
  fist: '握りこぶし',
  point: '指を立てる',
  peace: 'ピース',
  open: '手を開く',
  'side-open': '横向きに開く',
} satisfies Record<HandState['shape'], string>

const directions = ['上向き', '右上向き', '右向き', '右下向き', '下向き', '左下向き', '左向き', '左上向き'] as const

const propNames = handNames.filter((name) => name === 'book' || name === 'scene-open' || isGesture(name))
const handPoses = handNames.filter((name) => name !== 'none' && !propNames.some((prop) => prop === name))

export const neutralNeck = { yaw: 0, pitch: 0 } as const satisfies NeckPose

export function degrees(radians: number): number {
  return Math.round(((radians * 180) / Math.PI) * 1000) / 1000
}

function radians(degrees: number): number {
  return (degrees * Math.PI) / 180
}

type Side = keyof HandPairState

function defaultHand(side: Side): HandState {
  return { shape: 'open', pose: { position: { x: side === 'left' ? 70 : 250, y: 152 }, rotation: { r: 0 } } }
}

function PoseNumber({
  value,
  rawValue = value,
  min,
  max,
  label,
  onChange,
  onRollback,
  onFinish,
}: {
  value: number
  rawValue?: number
  min: number
  max: number
  label: string
  onChange: (value: number, continuation: boolean) => void
  onRollback: (raw: number) => void
  onFinish: () => void
}) {
  const { t } = useI18n()
  const errorId = useId()
  const [text, setText] = useState<string | null>(null)
  const initial = useRef<number | null>(null)
  const edited = useRef(false)
  const isValid = (number: number) => Number.isFinite(number) && number >= min && number <= max
  const invalid = text !== null && (text === '' || !isValid(Number(text)))
  function finish(cancel = false) {
    if (edited.current) {
      if ((cancel || invalid) && initial.current !== null) onRollback(initial.current)
      onFinish()
    }
    edited.current = false
    initial.current = null
    setText(null)
  }
  return (
    <div className="scene-studio-field">
      <label htmlFor={errorId + '-input'}>{label}</label>
      <input
        id={errorId + '-input'}
        type="number"
        inputMode="decimal"
        min={min}
        max={max}
        step="any"
        value={text ?? value}
        data-scene-pose-editing={text !== null ? '' : undefined}
        aria-invalid={invalid}
        aria-describedby={invalid ? errorId : undefined}
        onChange={(event) => {
          const { value: nextText, valueAsNumber } = event.currentTarget
          setText(nextText)
          if (!isValid(valueAsNumber) || valueAsNumber === value) return
          if (!edited.current) initial.current = rawValue
          onChange(valueAsNumber, edited.current)
          edited.current = true
        }}
        onBlur={() => finish()}
        onKeyDown={(event) => {
          if (event.key === 'Enter' && text !== null) {
            event.preventDefault()
            if (!invalid) finish()
          } else if (event.key === 'Escape' && text !== null) {
            event.preventDefault()
            finish(true)
          }
        }}
      />
      {invalid && (
        <small id={errorId} className="scene-studio-error">
          {t('{min}〜{max} の数値を入力', { min, max })}
        </small>
      )}
    </div>
  )
}

function HandFields({
  side,
  value,
  onChange,
  onFinish,
}: {
  side: Side
  value: HandState | undefined
  onChange: (hand: HandState | undefined, continuation?: boolean) => void
  onFinish: () => void
}) {
  const { t } = useI18n()
  const hand = t(side === 'left' ? '左手' : '右手')
  const lastVisible = useRef<HandState | undefined>(undefined)
  function changeCoordinate(axis: 'x' | 'y', coordinate: number, continuation: boolean) {
    if (!value) return
    onChange(
      {
        ...value,
        pose: { ...value.pose, position: { ...value.pose.position, [axis]: coordinate } },
      },
      continuation
    )
  }
  return (
    <fieldset className="scene-studio-pose-card">
      <legend>{hand}</legend>
      <label className="scene-studio-visibility">
        <input
          type="checkbox"
          checked={value !== undefined}
          onChange={(event) => {
            if (value) lastVisible.current = value
            onChange(event.currentTarget.checked ? (lastVisible.current ?? defaultHand(side)) : undefined)
          }}
        />
        {t('{hand}を表示', { hand })}
      </label>
      {value && (
        <>
          <label className="scene-studio-field">
            <span>{t('{hand}の開き方', { hand })}</span>
            <select
              value={value.shape}
              onChange={(event) => {
                const shape = handShapes.find((choice) => choice === event.currentTarget.value)
                if (shape) onChange({ ...value, shape })
              }}
            >
              {handShapes.map((shape) => (
                <option key={shape} value={shape}>
                  {t(shapes[shape])}
                </option>
              ))}
            </select>
          </label>
          <div className="scene-studio-pose-coordinates">
            <PoseNumber
              label={t('{hand}の X 座標', { hand })}
              value={value.pose.position.x}
              min={poseLimits.x[0]}
              max={poseLimits.x[1]}
              onChange={(x, continuation) => changeCoordinate('x', x, continuation)}
              onRollback={(x) => changeCoordinate('x', x, true)}
              onFinish={onFinish}
            />
            <PoseNumber
              label={t('{hand}の Y 座標', { hand })}
              value={value.pose.position.y}
              min={poseLimits.y[0]}
              max={poseLimits.y[1]}
              onChange={(y, continuation) => changeCoordinate('y', y, continuation)}
              onRollback={(y) => changeCoordinate('y', y, true)}
              onFinish={onFinish}
            />
          </div>
          <label className="scene-studio-field">
            <span>{t('{hand}の向き', { hand })}</span>
            <select
              value={handSpriteColumnFromRotationUnits(handRotationUnits(value.pose.rotation.r)) * 45}
              onChange={(event) =>
                onChange({
                  ...value,
                  pose: { ...value.pose, rotation: { r: radians(Number(event.currentTarget.value)) } },
                })
              }
            >
              {directions.map((direction, index) => (
                <option key={direction} value={index * 45}>
                  {t('{direction}（{degrees}°）', { direction: t(direction), degrees: index * 45 })}
                </option>
              ))}
            </select>
          </label>
        </>
      )}
    </fieldset>
  )
}

export function HandsField({
  value,
  onChange,
  onFinish,
}: {
  value: Values['hands']
  onChange: (value: Values['hands'], continuation?: boolean) => void
  onFinish: () => void
}) {
  const { t } = useI18n()
  function renderPreset(preset: HandPreset) {
    return (
      <option key={preset} value={preset}>
        {t(handLabels[preset])}
      </option>
    )
  }
  return (
    <>
      <label className="scene-studio-field" data-inspector-value>
        <span>{t('手と小道具')}</span>
        <select
          value={typeof value === 'string' ? value : 'custom'}
          onChange={(event) => {
            const choice = event.currentTarget.value
            if (choice === 'custom' && typeof value === 'string') {
              onChange(handsForPreset(value) ?? { left: defaultHand('left'), right: defaultHand('right') })
            } else {
              const preset = handNames.find((name) => name === choice)
              if (preset) onChange(preset)
            }
          }}
        >
          {renderPreset('none')}
          <option value="custom">{t('自由に手を配置')}</option>
          <optgroup label={t('手のポーズ')}>{handPoses.map(renderPreset)}</optgroup>
          <optgroup label={t('小道具')}>{propNames.map(renderPreset)}</optgroup>
        </select>
      </label>
      {typeof value !== 'string' && (
        <>
          <p className="scene-studio-help">{t('画面の左上が原点です。X は右へ、Y は下へ増えます。')}</p>
          {(['left', 'right'] as const).map((side) => (
            <HandFields
              key={side}
              side={side}
              value={value[side]}
              onChange={(hand, continuation) => {
                const next = { ...value }
                if (hand) next[side] = hand
                else delete next[side]
                onChange(next, continuation)
              }}
              onFinish={onFinish}
            />
          ))}
        </>
      )}
    </>
  )
}

const neckLabels = {
  yaw: '首のヨー（度）',
  pitch: '首のピッチ（度）',
} satisfies Record<keyof NeckPose, string>

export function NeckField({
  value,
  onChange,
  onFinish,
}: {
  value: NeckPose
  onChange: (value: NeckPose, continuation?: boolean) => void
  onFinish: () => void
}) {
  const { t } = useI18n()
  return (
    <div className="scene-studio-pose-card">
      <p className="scene-studio-help">{t('ヨーで左右、ピッチで上下の向きを変えます。')}</p>
      {(['yaw', 'pitch'] as const).map((axis) => {
        const label = t(neckLabels[axis])
        const [min, max] = poseLimits[axis].map(degrees)
        const valueInDegrees = degrees(value[axis])
        const edit = (next: number, continuation?: boolean) =>
          onChange({ ...value, [axis]: radians(next) }, continuation)
        return (
          <div className="scene-studio-neck-axis" data-inspector-value key={axis}>
            <PoseNumber
              label={label}
              value={valueInDegrees}
              rawValue={value[axis]}
              min={min}
              max={max}
              onChange={edit}
              onRollback={(raw) => onChange({ ...value, [axis]: raw }, true)}
              onFinish={onFinish}
            />
            <input
              type="range"
              min={min}
              max={max}
              step={1}
              value={valueInDegrees}
              aria-label={t('{axis} スライダー', { axis: label })}
              onChange={(event) => edit(event.currentTarget.valueAsNumber)}
            />
          </div>
        )
      })}
      <Button type="button" size="sm" variant="outline" onClick={() => onChange(neutralNeck)}>
        {t('首を正面に戻す')}
      </Button>
    </div>
  )
}
