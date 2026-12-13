import { Copy, Minus, Plus, Trash2 } from 'lucide-react'
import { useCallback, useMemo, useRef, useState, type FocusEvent, type FormEvent } from 'react'

import { useI18n } from '@/app/i18n-provider'
import { Button } from '@/components/ui/button'
import {
  deleteKey,
  exportMod,
  expressions,
  indexTimeline,
  moveCue,
  resize,
  sample,
  setKey,
  type Track,
  type Values,
} from './model'
import { ScenePreview } from './scene-preview'
import { SceneTimeline, trackLabels, type KeySelection, type Selection } from './scene-timeline'

const options = {
  expression: expressions.map((name) => ({
    value: name,
    label: {
      NEUTRAL: 'ふつう',
      ANGRY: 'おこった',
      SAD: 'かなしい',
      HAPPY: 'うれしい',
      SLEEPY: 'ねむい',
      DOUBTFUL: 'こまった',
      COLD: 'さむい',
      HOT: 'あつい',
    }[name],
  })),
  hands: [
    { value: 'none', label: 'なし' },
    { value: 'book', label: '本を持つ' },
    { value: 'think', label: '考えるポーズ' },
    { value: 'point', label: '指を立てる' },
    { value: 'open', label: '両手を開く' },
  ],
  prop: [
    { value: 'none', label: 'なし' },
    { value: 'book', label: '本' },
  ],
  effect: [
    { value: null, label: 'なし' },
    { value: 'thinking', label: '思案' },
    { value: 'idea', label: 'ひらめき' },
  ],
} as const satisfies Record<Track, readonly { value: Values[Track]; label: string }[]>

const defaultValues = { expression: 'NEUTRAL', hands: 'none', prop: 'none', effect: null } as const satisfies Values
const zoomLevels = [1, 1.5, 2, 3, 4] as const
const seconds = (ms: number) => `${(ms / 1000).toFixed(3)} s`
const integer = (value: string) => (/^\d+$/.test(value) ? Number(value) : Number.NaN)

export function SceneStudioPage() {
  const { t } = useI18n()
  const [draft, setDraft] = useState(sample)
  const [selection, setSelection] = useState<Selection>({ kind: 'key', track: 'expression', atMs: 0 })
  const [cursorRequest, setCursorRequest] = useState({ atMs: 0 })
  const [positionMs, setPositionMs] = useState<number | null>(null)
  const [playing, setPlaying] = useState(false)
  const [zoomIndex, setZoomIndex] = useState(0)
  const [timeDraft, setTimeDraft] = useState<string | null>(null)
  const [durationDraft, setDurationDraft] = useState<string | null>(null)
  const [keyError, setKeyError] = useState('')
  const [durationError, setDurationError] = useState('')
  const [copyResult, setCopyResult] = useState<{ code: string; success: boolean } | null>(null)
  const codeOutput = useRef<HTMLTextAreaElement>(null)
  const previewPanel = useRef<HTMLElement>(null)
  const code = useMemo(() => exportMod(draft), [draft])
  const timeline = useMemo(() => indexTimeline(draft), [draft])

  const selectedTime = selection.kind === 'track' ? null : selection.atMs
  const selectedTrack = selection.kind === 'group' ? null : selection.track
  const selectedCue = useMemo(() => draft.cues.find((cue) => cue.atMs === selectedTime), [draft, selectedTime])
  const selectedValue = selectedTrack ? selectedCue?.[selectedTrack] : undefined
  const timeOptions = useMemo(
    () =>
      draft.cues
        .filter((cue) => !selectedTrack || cue[selectedTrack] !== undefined)
        .map((cue) => (
          <option key={cue.atMs} value={cue.atMs}>
            {cue.atMs} ms
          </option>
        )),
    [draft, selectedTrack]
  )
  const cursor = Math.min(cursorRequest.atMs, draft.durationMs)
  const cursorPose = timeline.at(cursor)
  // An explicit seek back to the same cursor also restores the frame after a completed run.
  const previewCursor = useMemo(() => {
    const positionMs = Math.min(cursorRequest.atMs, draft.durationMs)
    return { positionMs, frame: timeline.at(positionMs).frame }
  }, [cursorRequest, draft.durationMs, timeline])
  const currentPosition = Math.min(positionMs ?? cursor, draft.durationMs)
  const values = playing ? timeline.at(currentPosition).values : cursorPose.values
  const keyCount = useMemo(() => draft.cues.reduce((sum, cue) => sum + Object.keys(cue).length - 1, 0), [draft])
  const durationValue = durationDraft ?? String(draft.durationMs)
  const timeValue = timeDraft ?? String(selectedTime ?? cursor)
  const hasTimeDraft = selectedTime !== null && timeValue !== String(selectedTime)
  const hasDurationDraft = durationValue !== String(draft.durationMs)
  const hasUnappliedDraft = hasTimeDraft || hasDurationDraft
  const zoom = zoomLevels[zoomIndex]

  const describeValue = useCallback(
    (track: Track, value: Values[Track] | undefined) => {
      const label = options[track].find((option) => option.value === value)?.label
      return t(label ?? '未設定')
    },
    [t]
  )

  const seek = useCallback((atMs: number) => setCursorRequest({ atMs }), [])

  const select = useCallback(
    (next: Selection) => {
      setSelection(next)
      setTimeDraft(null)
      setKeyError('')
      if (next.kind !== 'track') seek(next.atMs)
    },
    [seek]
  )

  const move = useCallback(
    (source: KeySelection, atMs: number) => {
      if (atMs === source.atMs) {
        select(source)
        return
      }
      try {
        if (source.kind === 'key') {
          const value = draft.cues.find((cue) => cue.atMs === source.atMs)?.[source.track]
          if (value === undefined) return
          setDraft(setKey(draft, source.track, source.atMs, atMs, value))
        } else {
          setDraft(moveCue(draft, source.atMs, atMs))
        }
        select({ ...source, atMs })
      } catch {
        setKeyError(t('重複しない時刻を 0〜{max} ms の整数で指定してください。', { max: draft.durationMs - 1 }))
      }
    },
    [draft, select, t]
  )

  function applyDuration(event: FormEvent<HTMLFormElement>) {
    event.preventDefault()
    try {
      const duration = integer(durationValue)
      const next = duration === draft.durationMs ? draft : resize(draft, duration)
      setDraft(next)
      setDurationDraft(null)
      setDurationError('')
      if (cursorRequest.atMs > next.durationMs) seek(next.durationMs)
    } catch {
      setDurationError(t('最後のキーより後の時刻を 1〜600000 ms の整数で指定してください。'))
    }
  }

  function applyTime(event: FormEvent<HTMLFormElement>) {
    event.preventDefault()
    if (selection.kind !== 'track') move(selection, integer(timeValue))
  }

  function editValue(track: Track, atMs: number, value: Values[Track]) {
    setDraft(setKey(draft, track, atMs, atMs, value))
    setKeyError('')
  }

  function addKey(track: Track) {
    const values = cursorPose.values
    const value = values[track] === undefined ? defaultValues[track] : values[track]
    try {
      setDraft(setKey(draft, track, null, cursor, value))
      select({ kind: 'key', track, atMs: cursor })
    } catch {
      setKeyError(t('キーを追加できません。編集カーソルを空いている時刻に移動してください。'))
    }
  }

  function removeKey(track: Track, atMs: number) {
    setDraft(deleteKey(draft, track, atMs))
    select({ kind: 'track', track })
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

  function revealFocusedControl(event: FocusEvent<HTMLDivElement>) {
    const panel = previewPanel.current
    if (!panel?.offsetHeight || panel.contains(event.target)) return
    const obstruction = panel.getBoundingClientRect().bottom + 6
    const bounds = event.target.getBoundingClientRect()
    const viewportBottom = window.innerHeight - 6
    if (bounds.top < obstruction) window.scrollBy({ top: bounds.top - obstruction })
    else if (bounds.bottom > viewportBottom && bounds.height < viewportBottom - obstruction) {
      window.scrollBy({ top: bounds.bottom - viewportBottom })
    }
  }

  return (
    <div className="scene-studio" onFocusCapture={revealFocusedControl}>
      <section ref={previewPanel} className="scene-studio-preview-panel" aria-labelledby="scene-preview-heading">
        <div className="scene-studio-preview-title">
          <div>
            <h1>Scene Studio</h1>
            <p>{t('サンプル「本を読む → 考える → ひらめく」')}</p>
          </div>
          <div className="scene-studio-readout">
            <h2 id="scene-preview-heading">{t('WASM シミュレーター')}</h2>
            <span data-playing={playing}>
              {t(positionMs === null ? 'プレビュー位置' : 'WASM 再生位置')} <b>{seconds(currentPosition)}</b>
            </span>
          </div>
        </div>
        <ScenePreview
          draft={draft}
          cursor={previewCursor}
          onPosition={setPositionMs}
          onPlaying={setPlaying}
          disabled={hasUnappliedDraft}
        />
      </section>

      <section className="scene-studio-panel" aria-labelledby="scene-timeline-heading">
        <div className="scene-studio-timeline-toolbar">
          <div className="scene-studio-timeline-title">
            <h2 id="scene-timeline-heading">{t('タイムライン')}</h2>
            <span>
              {t('編集カーソル')} <b>{seconds(cursor)}</b>
            </span>
          </div>
          <div className="scene-studio-timeline-tools">
            <div className="scene-studio-zoom" role="group" aria-label={t('タイムラインの表示倍率')}>
              <Button
                type="button"
                size="icon-sm"
                variant="outline"
                aria-label={t('縮小')}
                disabled={zoomIndex === 0}
                onClick={() => setZoomIndex(zoomIndex - 1)}
              >
                <Minus aria-hidden="true" />
              </Button>
              <span>{zoom * 100}%</span>
              <Button
                type="button"
                size="icon-sm"
                variant="outline"
                aria-label={t('拡大')}
                disabled={zoomIndex === zoomLevels.length - 1}
                onClick={() => setZoomIndex(zoomIndex + 1)}
              >
                <Plus aria-hidden="true" />
              </Button>
            </div>
            <form className="scene-studio-inline-form" noValidate onSubmit={applyDuration}>
              <label>
                <span>{t('長さ（ms）')}</span>
                <input
                  className="scene-studio-length"
                  type="number"
                  min={1}
                  max={600000}
                  step={1}
                  inputMode="numeric"
                  value={durationValue}
                  aria-invalid={Boolean(durationError)}
                  aria-describedby={durationError ? 'scene-duration-error' : undefined}
                  onChange={(event) => {
                    setDurationDraft(event.currentTarget.value)
                    setDurationError('')
                  }}
                />
              </label>
              <Button type="submit" size="sm" variant="outline">
                {t('長さを適用')}
              </Button>
            </form>
          </div>
          {durationError && (
            <p role="alert" id="scene-duration-error" className="scene-studio-error">
              {durationError}
            </p>
          )}
        </div>
        <div className="scene-studio-timeline-workspace">
          <SceneTimeline
            draft={draft}
            cursor={cursor}
            playbackPosition={playing ? currentPosition : undefined}
            zoom={zoom}
            selection={selection}
            values={values}
            describeValue={describeValue}
            onSeek={seek}
            onSelect={select}
            onMove={move}
          />
          <aside className="scene-studio-inspector" aria-labelledby="scene-edit-heading">
            <h3 id="scene-edit-heading">{selectedTrack ? t(trackLabels[selectedTrack]) : t('時刻グループ')}</h3>
            <label className="scene-studio-field">
              <span>{selectedTrack ? t('キーを選択') : t('グループを選択')}</span>
              <select
                value={selectedTime ?? ''}
                onChange={(event) => {
                  const atMs = Number(event.currentTarget.value)
                  select(selectedTrack ? { kind: 'key', track: selectedTrack, atMs } : { kind: 'group', atMs })
                }}
              >
                {selectedTime === null && (
                  <option value="" disabled>
                    {t('未選択')}
                  </option>
                )}
                {timeOptions}
              </select>
            </label>
            {selectedTime !== null && (
              <form className="scene-studio-inline-form" onSubmit={applyTime} noValidate>
                <label className="scene-studio-field">
                  <span>{t('時刻（ms）')}</span>
                  <input
                    type="number"
                    min={0}
                    max={draft.durationMs - 1}
                    step={1}
                    inputMode="numeric"
                    value={timeValue}
                    aria-invalid={Boolean(keyError && hasTimeDraft)}
                    aria-describedby={keyError ? 'scene-key-error' : undefined}
                    onChange={(event) => {
                      setTimeDraft(event.currentTarget.value)
                      setKeyError('')
                    }}
                  />
                </label>
                <Button type="submit" size="sm" variant="outline">
                  {t('時刻を適用')}
                </Button>
              </form>
            )}
            {selection.kind === 'key' && (
              <label className="scene-studio-field">
                <span>{t(trackLabels[selection.track])}</span>
                <select
                  value={selectedValue ?? 'none'}
                  onChange={(event) => {
                    const option = options[selection.track].find(
                      (choice) => (choice.value ?? 'none') === event.currentTarget.value
                    )
                    if (option) editValue(selection.track, selection.atMs, option.value)
                  }}
                >
                  {options[selection.track].map((option) => (
                    <option key={option.value ?? 'none'} value={option.value ?? 'none'}>
                      {t(option.label)}
                    </option>
                  ))}
                </select>
              </label>
            )}
            {selectedTrack ? (
              <div className="scene-studio-key-actions">
                <Button type="button" size="sm" variant="outline" onClick={() => addKey(selectedTrack)}>
                  <Plus aria-hidden="true" />
                  {t('キーを追加')}
                </Button>
                {selection.kind === 'key' && (
                  <Button
                    type="button"
                    size="sm"
                    variant="ghost"
                    disabled={keyCount <= 1}
                    onClick={() => removeKey(selection.track, selection.atMs)}
                  >
                    <Trash2 aria-hidden="true" />
                    {t('キーを削除')}
                  </Button>
                )}
              </div>
            ) : (
              <p className="scene-studio-help">{t('この時刻の全トラックのキーをまとめて移動します。')}</p>
            )}
            {keyError && (
              <p id="scene-key-error" role="alert" className="scene-studio-error">
                {keyError}
              </p>
            )}
          </aside>
        </div>
        <p className="scene-studio-editor-hint">
          {t(
            '目盛りでプレビューをスクラブできます。キーやグループはドラッグで移動し、正確な時刻は入力欄で指定できます。'
          )}
        </p>
      </section>

      <section className="scene-studio-panel scene-studio-export" aria-labelledby="scene-export-heading">
        <div className="scene-studio-panel-title">
          <h2 id="scene-export-heading">{t('MOD コード')}</h2>
        </div>
        <div className="scene-studio-export-body">
          <p className="scene-studio-help">
            {hasUnappliedDraft
              ? t('時刻と長さの変更を適用してからビルド・コピーしてください。')
              : t('コピーしたコードを Host API 9 の MOD の mod.ts に貼り付けます。')}
          </p>
          <textarea
            ref={codeOutput}
            className="scene-studio-code"
            aria-labelledby="scene-export-heading"
            value={hasUnappliedDraft ? '' : code}
            readOnly
            spellCheck={false}
            wrap="off"
            rows={6}
          />
          <div className="scene-studio-export-actions">
            {!hasUnappliedDraft && copyResult?.code === code && (
              <p role="status" className="scene-studio-help">
                {copyResult.success ? t('コードをコピーしました。') : t('選択したコードを手動でコピーしてください。')}
              </p>
            )}
            <Button type="button" variant="outline" size="sm" onClick={copyCode} disabled={hasUnappliedDraft}>
              <Copy aria-hidden="true" />
              {t('コードをコピー')}
            </Button>
          </div>
        </div>
      </section>
    </div>
  )
}
