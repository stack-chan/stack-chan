import { Copy, Pause, Play, RotateCcw } from 'lucide-react'
import { useEffect, useMemo, useRef, useState, type FormEvent } from 'react'

import { useI18n } from '@/app/i18n-provider'
import { Button } from '@/components/ui/button'
import { durationMs, exportMod, expressions, frameAt, sample, timelineFor, type Keyframe } from './model'
import { ScenePreview } from './scene-preview'

const expressionLabels: Record<Keyframe['expression'], string> = {
  NEUTRAL: 'ふつう',
  ANGRY: 'おこった',
  SAD: 'かなしい',
  HAPPY: 'うれしい',
  SLEEPY: 'ねむい',
  DOUBTFUL: 'こまった',
  COLD: 'さむい',
  HOT: 'あつい',
}

const handChoices = ['book', 'think', 'point', 'open', 'none'] as const
const handLabels: Record<Keyframe['hands'], string> = {
  book: '本を持つ',
  think: '考えるポーズ',
  point: '指を立てる',
  open: '両手を開く',
  none: 'なし',
}

const propChoices = ['book', 'none'] as const
const propLabels: Record<Keyframe['prop'], string> = { book: '本', none: 'なし' }

const effectChoices = ['none', 'thinking', 'idea'] as const
const effectLabels: Record<(typeof effectChoices)[number], string> = {
  none: 'なし',
  thinking: '思案',
  idea: 'ひらめき',
}

const seconds = (ms: number) => (ms / 1000).toFixed(3)

function ValueSelect<Value extends string>({
  name,
  choices,
  labels,
  value,
  onChange,
}: {
  name: string
  choices: readonly Value[]
  labels: Record<Value, string>
  value: Value
  onChange: (value: Value) => void
}) {
  const { t } = useI18n()
  return (
    <label className="scene-studio-field">
      <span>{t(name)}</span>
      <select
        value={value}
        onChange={(event) => {
          const choice = choices.find((candidate) => candidate === event.target.value)
          if (choice !== undefined) onChange(choice)
        }}
      >
        {choices.map((choice) => (
          <option value={choice} key={choice}>
            {t(labels[choice])}
          </option>
        ))}
      </select>
    </label>
  )
}

export function SceneStudioPage() {
  const { t } = useI18n()
  const [keys, setKeys] = useState(sample)
  const [selectedIndex, setSelectedIndex] = useState(0)
  const [positionMs, setPositionMs] = useState(0)
  const [playFromMs, setPlayFromMs] = useState<number | null>(null)
  const [timeDraft, setTimeDraft] = useState(String(sample[0].atMs))
  const [timeError, setTimeError] = useState(false)
  const [copyResult, setCopyResult] = useState<{ code: string; success: boolean } | null>(null)
  const codeOutput = useRef<HTMLTextAreaElement>(null)

  const selected = keys[selectedIndex]
  const active = frameAt(keys, positionMs)
  const activeIndex = keys.findIndex((key) => key.atMs === active?.atMs)
  const hasTimeDraft = timeDraft !== String(selected.atMs)
  const timeline = useMemo(() => timelineFor(keys), [keys])
  const code = useMemo(() => exportMod(keys), [keys])
  const activeFrame = timeline.cues.find((cue) => cue.atMs === active?.atMs)?.frame
  const playing = playFromMs !== null
  const finished = positionMs === durationMs
  const minimumTime = selectedIndex > 0 ? keys[selectedIndex - 1].atMs + 1 : 0
  const maximumTime = selectedIndex + 1 < keys.length ? keys[selectedIndex + 1].atMs - 1 : durationMs - 1
  const poseDescription = active
    ? [
        t(expressionLabels[active.expression]),
        t(handLabels[active.hands]),
        ...(active.prop === 'none' ? [] : [t(propLabels[active.prop])]),
        ...(active.effect ? [t(effectLabels[active.effect])] : []),
      ].join(' · ')
    : t('最初のキーフレームの前')

  useEffect(() => {
    const start = playFromMs
    if (start === null) return
    const startedAt = performance.now()
    let requestId: number
    const tick = (now: number) => {
      const elapsed = Math.max(0, Math.floor(now - startedAt))
      const next = Math.min(durationMs, start + elapsed)
      setPositionMs(next)
      if (next === durationMs) setPlayFromMs(null)
      else requestId = requestAnimationFrame(tick)
    }
    requestId = requestAnimationFrame(tick)
    return () => cancelAnimationFrame(requestId)
  }, [playFromMs])

  function seek(position: number) {
    setPlayFromMs(null)
    setPositionMs(position)
  }

  function togglePlayback() {
    if (playing) setPlayFromMs(null)
    else {
      const start = finished ? 0 : positionMs
      setPositionMs(start)
      setPlayFromMs(start)
    }
  }

  function selectKey(index: number) {
    const key = keys[index]
    setSelectedIndex(index)
    setTimeDraft(String(key.atMs))
    setTimeError(false)
    seek(key.atMs)
  }

  function updateKey(changes: Partial<Keyframe>) {
    const updated = { ...selected, ...changes }
    setKeys((previous) => previous.map((key, index) => (index === selectedIndex ? updated : key)))
    setCopyResult(null)
    seek(updated.atMs)
  }

  function applyTime(event: FormEvent<HTMLFormElement>) {
    event.preventDefault()
    const atMs = Number(timeDraft)
    if (!/^\d+$/.test(timeDraft) || atMs < minimumTime || atMs > maximumTime) {
      setTimeError(true)
      return
    }
    setTimeDraft(String(atMs))
    setTimeError(false)
    updateKey({ atMs })
  }

  async function copyCode() {
    try {
      await navigator.clipboard.writeText(code)
      setCopyResult({ code, success: true })
    } catch {
      if (codeOutput.current?.value === code) {
        codeOutput.current.focus()
        codeOutput.current.select()
      }
      setCopyResult({ code, success: false })
    }
  }

  return (
    <div className="scene-studio">
      <header className="scene-studio-intro">
        <h1>Scene Studio</h1>
        <p>{t('サンプル「本を読む → 考える → ひらめく」')}</p>
      </header>

      <div className="scene-studio-workspace">
        <section className="scene-studio-panel" aria-labelledby="scene-preview-heading">
          <div className="scene-studio-panel-title">
            <h2 id="scene-preview-heading">{t('プレビューとタイムライン')}</h2>
            <span className="scene-studio-clock" aria-hidden="true">
              <b>{seconds(positionMs)}</b> / {seconds(durationMs)} s
            </span>
          </div>
          <ScenePreview cue={active} frame={activeFrame} label={poseDescription} />
          <p className="scene-studio-preview-caption">
            {activeIndex >= 0 && <strong>{t('キーフレーム {index} を表示', { index: activeIndex + 1 })}</strong>}
            {poseDescription}
          </p>

          <div className="scene-studio-transport">
            <Button className="scene-studio-play" type="button" onClick={togglePlayback}>
              {playing ? (
                <Pause aria-hidden="true" />
              ) : finished ? (
                <RotateCcw aria-hidden="true" />
              ) : (
                <Play aria-hidden="true" />
              )}
              {playing ? t('一時停止') : finished ? t('もう一度再生') : t('再生')}
            </Button>
            <div className="scene-studio-ruler">
              <input
                type="range"
                min={0}
                max={durationMs}
                step={1}
                value={positionMs}
                aria-label={t('再生位置')}
                aria-valuetext={`${seconds(positionMs)} s`}
                onChange={(event) => seek(Number(event.target.value))}
              />
              <div className="scene-studio-ticks" aria-hidden="true">
                <span>0 s</span>
                <span>2 s</span>
                <span>4 s</span>
                <span>6 s</span>
              </div>
            </div>
          </div>

          <div className="scene-studio-key-list">
            {keys.map((key, index) => (
              <button
                type="button"
                key={index}
                className="scene-studio-key"
                aria-pressed={index === selectedIndex}
                data-current={active?.atMs === key.atMs}
                onClick={() => selectKey(index)}
              >
                <span>{t('キーフレーム {index}', { index: index + 1 })}</span>
                <strong>{seconds(key.atMs)} s</strong>
              </button>
            ))}
          </div>
        </section>

        <section className="scene-studio-panel scene-studio-inspector" aria-labelledby="scene-edit-heading">
          <div className="scene-studio-panel-title">
            <h2 id="scene-edit-heading">{t('キーフレーム {index} の編集', { index: selectedIndex + 1 })}</h2>
          </div>
          <div className="scene-studio-inspector-body">
            <p className="scene-studio-help">
              {t('キーフレームを選んで編集します。時刻は適用ボタンで確定し、ポーズなどの変更はすぐに反映します。')}
            </p>
            <form onSubmit={applyTime} noValidate>
              <div className="scene-studio-time-field">
                <label className="scene-studio-field">
                  <span>{t('時刻（ms）')}</span>
                  <input
                    type="number"
                    min={minimumTime}
                    max={maximumTime}
                    step={1}
                    inputMode="numeric"
                    value={timeDraft}
                    aria-invalid={timeError}
                    aria-describedby="scene-time-range"
                    onChange={(event) => {
                      setTimeDraft(event.target.value)
                      setTimeError(false)
                    }}
                  />
                </label>
                <Button type="submit" variant="outline">
                  {t('時刻を適用')}
                </Button>
              </div>
              <p
                id="scene-time-range"
                className={`scene-studio-help${timeError ? ' scene-studio-error' : ''}`}
                role={timeError ? 'alert' : undefined}
              >
                {timeError
                  ? t('{min}〜{max} ms の整数を入力してください。', { min: minimumTime, max: maximumTime })
                  : t('入力範囲 {min}〜{max} ms', { min: minimumTime, max: maximumTime })}
              </p>
            </form>

            <div className="scene-studio-options">
              <ValueSelect
                name="表情"
                choices={expressions}
                labels={expressionLabels}
                value={selected.expression}
                onChange={(expression) => updateKey({ expression })}
              />
              <ValueSelect
                name="手のポーズ"
                choices={handChoices}
                labels={handLabels}
                value={selected.hands}
                onChange={(hands) => updateKey({ hands })}
              />
              <ValueSelect
                name="小道具"
                choices={propChoices}
                labels={propLabels}
                value={selected.prop}
                onChange={(prop) => updateKey({ prop })}
              />
              <ValueSelect
                name="エフェクト"
                choices={effectChoices}
                labels={effectLabels}
                value={selected.effect ?? 'none'}
                onChange={(effect) => updateKey({ effect: effect === 'none' ? null : effect })}
              />
            </div>

            <p className="scene-studio-help scene-studio-limits">
              {t(
                'プレビューは簡略化した 2D 表示です。実機ではテーマ、まばたき、エフェクトの動き、再生終了後の表示が異なります。'
              )}{' '}
              {t('本のページ線はプレビュー用です。MOD では本を単色の四角で表示します。')}
            </p>
          </div>
        </section>
      </div>

      <section className="scene-studio-panel scene-studio-export" aria-labelledby="scene-export-heading">
        <div className="scene-studio-panel-title">
          <h2 id="scene-export-heading">{t('MOD コード')}</h2>
          <Button type="button" variant="outline" onClick={copyCode} disabled={hasTimeDraft}>
            <Copy aria-hidden="true" />
            {t('コードをコピー')}
          </Button>
        </div>
        <div className="scene-studio-export-body">
          <p className="scene-studio-help">
            {hasTimeDraft
              ? t('時刻の変更を適用するとコードに反映します。')
              : t('コピーしたコードを Host API 9 の MOD の mod.ts に貼り付けます。')}
          </p>
          <textarea
            ref={codeOutput}
            className="scene-studio-code"
            aria-labelledby="scene-export-heading"
            value={hasTimeDraft ? '' : code}
            readOnly
            spellCheck={false}
            wrap="off"
            rows={6}
          />
          {!hasTimeDraft && copyResult?.code === code && (
            <p role="status" className="scene-studio-help">
              {copyResult.success ? t('コードをコピーしました。') : t('選択したコードを手動でコピーしてください。')}
            </p>
          )}
        </div>
      </section>
    </div>
  )
}
