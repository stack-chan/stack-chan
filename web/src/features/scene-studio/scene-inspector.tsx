import { ChevronDown, Plus, SlidersHorizontal, Trash2 } from 'lucide-react'
import { useCallback } from 'react'

import { useI18n } from '@/app/i18n-provider'
import { Button } from '@/components/ui/button'

import { effects, expressions, type Track, type Values } from './model'
import { HandsField, NeckField, degrees, handLabels } from './scene-pose-fields'
import { trackLabels } from './scene-timeline'
import { type useSceneDocument } from './use-scene-document'

const effectLabels = {
  heart: 'ハート',
  angry: '怒りマーク',
  sweat: '汗',
  tear: '涙',
  sleepy: '眠気',
  gloom: '落ち込み',
  thinking: '思案',
  idea: 'ひらめき',
  listening: '耳をすます',
  surprised: '驚き',
  blush: '赤面',
  shiver: '震え',
} satisfies Record<NonNullable<Values['effect']>, string>

const expressionLabels = {
  NEUTRAL: 'ふつう',
  ANGRY: 'おこった',
  SAD: 'かなしい',
  HAPPY: 'うれしい',
  SLEEPY: 'ねむい',
  DOUBTFUL: 'こまった',
  COLD: 'さむい',
  HOT: 'あつい',
} satisfies Record<Values['expression'], string>

const options = {
  expression: expressions.map((value) => ({ value, label: expressionLabels[value] })),
  effect: [{ value: null, label: 'なし' }, ...effects.map((value) => ({ value, label: effectLabels[value] }))],
}

export const cueLimitMessage =
  'Host が扱えるキーはアニメーションのコマも含めて 256 個までです。小道具アニメーションの区間を短くするか、キーを減らしてください。'

export function useDescribeSceneValue() {
  const { t } = useI18n()
  return useCallback(
    (track: Track, values: Partial<Values>) => {
      if (track === 'hands') {
        const hands = values.hands
        return t(hands === undefined ? '未設定' : typeof hands === 'string' ? handLabels[hands] : '自由に手を配置')
      }
      if (track === 'neck') {
        return values.neck
          ? t('左右 {yaw}° / 上下 {pitch}°', { yaw: degrees(values.neck.yaw), pitch: degrees(values.neck.pitch) })
          : t('未設定')
      }
      const label = options[track].find((option) => option.value === values[track])?.label
      return t(label ?? '未設定')
    },
    [t]
  )
}

export function SceneInspector({
  scene,
  expanded,
  onToggle,
}: {
  scene: ReturnType<typeof useSceneDocument>
  expanded: boolean
  onToggle: () => void
}) {
  const { t } = useI18n()
  const { draft, selection, selectedTime, selectedTrack, selectedCue } = scene
  const optionTrack = selectedTrack === 'expression' || selectedTrack === 'effect' ? selectedTrack : null
  const title = t(selectedTrack ? trackLabels[selectedTrack] : '時刻グループ')
  const errorMessages = {
    limit: t(cueLimitMessage),
    time: t('重複しない時刻を 0〜{max} ms の整数で指定してください。', { max: draft.durationMs - 1 }),
    collision: t('重複しない時刻を 0〜{max} ms の整数で指定してください。', { max: draft.durationMs - 1 }),
    value: t('キーを変更できません。'),
    add: t('キーを追加できません。編集カーソルを空いている時刻に移動してください。'),
    delete: t('キーを削除できません。'),
  }
  return (
    <aside className="scene-studio-inspector" aria-labelledby="scene-edit-heading" data-expanded={expanded}>
      <div className="scene-studio-inspector-heading">
        <h3 id="scene-edit-heading">
          <SlidersHorizontal aria-hidden="true" />
          {title}
        </h3>
        {selectedTime !== null && <span>{selectedTime} ms</span>}
      </div>
      <button
        className="scene-studio-inspector-toggle"
        type="button"
        aria-label={t('キーの編集')}
        aria-controls="scene-inspector-fields"
        aria-expanded={expanded}
        onClick={onToggle}
      >
        <SlidersHorizontal aria-hidden="true" />
        <span>{t('キーの編集')}</span>
        <small>{title}</small>
        <ChevronDown className="scene-studio-inspector-chevron" aria-hidden="true" />
      </button>
      <div id="scene-inspector-fields" className="scene-studio-inspector-fields">
        <label className="scene-studio-field">
          <span>{t(selectedTrack ? 'キーを選択' : 'グループを選択')}</span>
          <select
            value={selectedTime ?? ''}
            onChange={(event) => {
              const atMs = Number(event.currentTarget.value)
              scene.select(selectedTrack ? { kind: 'key', track: selectedTrack, atMs } : { kind: 'group', atMs })
            }}
          >
            {selectedTime === null && (
              <option value="" disabled>
                {t('未選択')}
              </option>
            )}
            {draft.cues.map((cue) =>
              !selectedTrack || cue[selectedTrack] !== undefined ? (
                <option key={cue.atMs} value={cue.atMs}>
                  {cue.atMs} ms
                </option>
              ) : null
            )}
          </select>
        </label>
        {selectedTime !== null && (
          <form
            className="scene-studio-inline-form"
            onSubmit={(event) => {
              event.preventDefault()
              scene.applyTime()
            }}
            noValidate
          >
            <label className="scene-studio-field">
              <span>{t('時刻（ms）')}</span>
              <input
                type="number"
                min={0}
                max={draft.durationMs - 1}
                step={1}
                inputMode="numeric"
                value={scene.timeValue}
                aria-invalid={Boolean(scene.keyError && scene.hasTimeDraft)}
                aria-describedby={scene.keyError ? 'scene-key-error' : undefined}
                onChange={(event) => scene.setTimeDraft(event.currentTarget.value)}
              />
            </label>
            <Button type="submit" size="sm" variant="outline">
              {t('時刻を適用')}
            </Button>
          </form>
        )}
        {selection.kind === 'key' && optionTrack && (
          <label className="scene-studio-field" data-inspector-value>
            <span>{t(trackLabels[optionTrack])}</span>
            <select
              value={selectedCue?.[optionTrack] ?? 'none'}
              onChange={(event) => {
                const option = options[optionTrack].find(
                  (choice) => (choice.value ?? 'none') === event.currentTarget.value
                )
                if (option) scene.editValue(optionTrack, selection.atMs, option.value)
              }}
            >
              {options[optionTrack].map((option) => (
                <option key={option.value ?? 'none'} value={option.value ?? 'none'}>
                  {t(option.label)}
                </option>
              ))}
            </select>
          </label>
        )}
        {selection.kind === 'key' && selection.track === 'hands' && selectedCue?.hands !== undefined && (
          <HandsField
            key={scene.selectionIdentity}
            value={selectedCue.hands}
            onChange={(value, continuation) => scene.editValue('hands', selection.atMs, value, continuation)}
            onFinish={scene.finishValueEdit}
          />
        )}
        {selection.kind === 'key' && selection.track === 'neck' && selectedCue?.neck !== undefined && (
          <NeckField
            key={scene.selectionIdentity}
            value={selectedCue.neck}
            onChange={(value, continuation) => scene.editValue('neck', selection.atMs, value, continuation)}
            onFinish={scene.finishValueEdit}
          />
        )}
        {selectedTrack ? (
          <div className="scene-studio-key-actions">
            <Button type="button" size="sm" variant="outline" onClick={() => scene.addKey(selectedTrack, scene.cursor)}>
              <Plus aria-hidden="true" />
              {t('キーを追加')}
            </Button>
            {selection.kind === 'key' && (
              <Button
                type="button"
                size="sm"
                variant="ghost"
                disabled={scene.keyCount <= 1}
                onClick={() => scene.removeKey(selection.track, selection.atMs)}
              >
                <Trash2 aria-hidden="true" />
                {t('キーを削除')}
              </Button>
            )}
          </div>
        ) : (
          <p className="scene-studio-help">{t('この時刻の全トラックのキーをまとめて移動します。')}</p>
        )}
        {scene.keyError && (
          <p id="scene-key-error" role="alert" className="scene-studio-error">
            {errorMessages[scene.keyError]}
          </p>
        )}
      </div>
    </aside>
  )
}
