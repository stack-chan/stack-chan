import { Copy, Minus, Plus, Trash2 } from 'lucide-react'
import { useCallback, useLayoutEffect, useMemo, useRef, useState, type FocusEvent, type FormEvent } from 'react'

import { useI18n } from '@/app/i18n-provider'
import { Button, buttonVariants } from '@/components/ui/button'
import {
  SceneCueLimitError,
  deleteKey,
  effects,
  exportMod,
  expressions,
  heartSample,
  indexTimeline,
  isGesture,
  moveCue,
  resize,
  sample,
  sceneSample,
  setKey,
  type Draft,
  type Track,
  type Values,
} from './model'
import { HandsField, NeckField, degrees, handLabels, neutralNeck } from './scene-pose-fields'
import { ScenePreview } from './scene-preview'
import { SceneTimeline, trackLabels, type KeySelection, type Selection } from './scene-timeline'
import { normalizeSceneName, readEdit, readSend, stageSend } from './scene-transfer'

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
  effect: [{ value: null, label: 'なし' }, ...effects.map((value) => ({ value, label: effectLabels[value] }))],
} as const

const samples = [
  { id: 'reading', label: '本を読む → 考える → ひらめく', draft: sample },
  { id: 'scene', label: 'Scene MOD：考える → ひらめく', draft: sceneSample },
  { id: 'heart', label: '01-scene：ハート', draft: heartSample },
] as const

type SampleId = (typeof samples)[number]['id']

type SampleEditor = {
  name: string
  draft: Draft
  selection: Selection
  cursor: number
  timeDraft: string | null
  durationDraft: string | null
}

type ReceivedScene = {
  mode: 'edit' | 'retry'
  name: string
  draft: Draft
  edit: ReturnType<typeof readEdit>
}

function readStudioScene(): ReceivedScene | 'missing' | null {
  const mode = new URLSearchParams(window.location.search).get('scene')
  try {
    if (mode === 'retry') {
      const pending = readSend()
      return pending ? { ...pending, mode } : 'missing'
    }
    if (mode === 'edit') {
      const edit = readEdit()
      return edit ? { mode, name: edit.scene.name, draft: edit.scene.draft, edit } : 'missing'
    }
    return null
  } catch {
    return 'missing'
  }
}

function initialSelection(draft: Draft): Selection {
  const cue = draft.cues[0]
  return cue.expression === undefined
    ? { kind: 'group', atMs: cue.atMs }
    : { kind: 'key', track: 'expression', atMs: cue.atMs }
}

const defaultValues = {
  expression: 'NEUTRAL',
  hands: 'none',
  neck: neutralNeck,
  effect: null,
} as const satisfies Values
const zoomLevels = [1, 1.5, 2, 3, 4] as const
const seconds = (ms: number) => `${(ms / 1000).toFixed(3)} s`
const integer = (value: string) => (/^\d+$/.test(value) ? Number(value) : Number.NaN)

export function SceneStudioPage() {
  const { t } = useI18n()
  const [received] = useState(readStudioScene)

  if (received === 'missing') {
    return (
      <div className="scene-studio">
        <section className="scene-studio-panel" aria-labelledby="scene-studio-heading">
          <div className="scene-studio-panel-title">
            <h1 id="scene-studio-heading">Scene Studio</h1>
          </div>
          <div className="scene-studio-transfer-body">
            <p role="alert" className="scene-studio-error">
              {t('シーンを開けませんでした。ブロックエディターから開き直してください。')}
            </p>
            <div className="scene-studio-transfer-actions">
              <a className={buttonVariants({ variant: 'outline', size: 'lg' })} href="../editor/">
                {t('ブロックエディターに戻る')}
              </a>
            </div>
          </div>
        </section>
      </div>
    )
  }
  return <SceneStudioEditor received={received} />
}

function SceneStudioEditor({ received }: { received: ReceivedScene | null }) {
  const { t } = useI18n()
  const [sampleId, setSampleId] = useState<SampleId>('reading')
  const [name, setName] = useState(received?.name ?? '')
  const [draft, setDraft] = useState(received?.draft ?? sample)
  const [selection, setSelection] = useState<Selection>(() => initialSelection(draft))
  const [cursorRequest, setCursorRequest] = useState({ atMs: 0 })
  const [positionMs, setPositionMs] = useState<number | null>(null)
  const [playing, setPlaying] = useState(false)
  const [zoomIndex, setZoomIndex] = useState(0)
  const [timeDraft, setTimeDraft] = useState<string | null>(null)
  const [durationDraft, setDurationDraft] = useState<string | null>(null)
  const [keyError, setKeyError] = useState('')
  const [durationError, setDurationError] = useState('')
  const [sendError, setSendError] = useState<'name' | 'storage' | null>(null)
  const [copyResult, setCopyResult] = useState<{ code: string; success: boolean } | null>(null)
  const sampleEdits = useRef<Partial<Record<SampleId, SampleEditor>>>({})
  const codeOutput = useRef<HTMLTextAreaElement>(null)
  const nameInput = useRef<HTMLInputElement>(null)
  const previewPanel = useRef<HTMLElement>(null)
  useLayoutEffect(() => {
    const panel = previewPanel.current
    if (!panel || typeof ResizeObserver === 'undefined') return

    const root = document.documentElement
    const updateScrollPadding = () => {
      const height = panel.getBoundingClientRect().height
      const top = Number.parseFloat(getComputedStyle(panel).top)
      root.style.setProperty('--scene-studio-scroll-padding', `${Math.ceil(top + height) + 6}px`)
    }

    updateScrollPadding()
    const observer = new ResizeObserver(updateScrollPadding)
    observer.observe(panel)
    return () => {
      observer.disconnect()
      root.style.removeProperty('--scene-studio-scroll-padding')
    }
  }, [])

  const code = useMemo(() => exportMod(draft), [draft])
  const timeline = useMemo(() => indexTimeline(draft), [draft])

  const selectedTime = selection.kind === 'track' ? null : selection.atMs
  const selectedTrack = selection.kind === 'group' ? null : selection.track
  const selectedCue = useMemo(() => draft.cues.find((cue) => cue.atMs === selectedTime), [draft, selectedTime])
  const optionTrack = selectedTrack === 'expression' || selectedTrack === 'effect' ? selectedTrack : null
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
  const hasGestures = draft.cues.some((cue) => isGesture(cue.hands))
  const hasNeck = draft.cues.some((cue) => cue.neck !== undefined)
  const keyCount = useMemo(() => draft.cues.reduce((sum, cue) => sum + Object.keys(cue).length - 1, 0), [draft])
  const durationValue = durationDraft ?? String(draft.durationMs)
  const timeValue = timeDraft ?? String(selectedTime ?? cursor)
  const hasTimeDraft = selectedTime !== null && timeValue !== String(selectedTime)
  const hasDurationDraft = durationValue !== String(draft.durationMs)
  const hasUnappliedDraft = hasTimeDraft || hasDurationDraft
  const zoom = zoomLevels[zoomIndex]
  const cueLimitMessage = t(
    'Host が扱えるキーはアニメーションのコマも含めて 256 個までです。小道具アニメーションの区間を短くするか、キーを減らしてください。'
  )

  const describeValue = useCallback(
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
      } catch (error) {
        setKeyError(
          error instanceof SceneCueLimitError
            ? cueLimitMessage
            : t('重複しない時刻を 0〜{max} ms の整数で指定してください。', { max: draft.durationMs - 1 })
        )
      }
    },
    [cueLimitMessage, draft, select, t]
  )

  function changeSample(id: string) {
    const next = samples.find((entry) => entry.id === id)
    if (!next || next.id === sampleId) return

    sampleEdits.current[sampleId] = { name, draft, selection, cursor, timeDraft, durationDraft }
    const saved = sampleEdits.current[next.id]
    setSampleId(next.id)
    setName(saved?.name ?? '')
    setDraft(saved?.draft ?? next.draft)
    setSelection(saved?.selection ?? initialSelection(next.draft))
    setTimeDraft(saved?.timeDraft ?? null)
    setDurationDraft(saved?.durationDraft ?? null)
    setKeyError('')
    setDurationError('')
    setSendError(null)
    setCopyResult(null)
    setPositionMs(null)
    setPlaying(false)
    seek(saved?.cursor ?? 0)
  }

  function applyDuration(event: FormEvent<HTMLFormElement>) {
    event.preventDefault()
    try {
      const duration = integer(durationValue)
      const next = duration === draft.durationMs ? draft : resize(draft, duration)
      setDraft(next)
      setDurationDraft(null)
      setDurationError('')
      if (cursorRequest.atMs > next.durationMs) seek(next.durationMs)
    } catch (error) {
      setDurationError(
        error instanceof SceneCueLimitError
          ? cueLimitMessage
          : t('最後のキーより後の時刻を 1〜600000 ms の整数で指定してください。')
      )
    }
  }

  function applyTime(event: FormEvent<HTMLFormElement>) {
    event.preventDefault()
    if (selection.kind !== 'track') move(selection, integer(timeValue))
  }

  function sendScene(event: FormEvent<HTMLFormElement>) {
    if (hasUnappliedDraft) {
      event.preventDefault()
      return
    }

    let sceneName: string
    try {
      sceneName = normalizeSceneName(name)
    } catch {
      event.preventDefault()
      setSendError('name')
      nameInput.current?.focus()
      return
    }

    const submitter = (event.nativeEvent as SubmitEvent).submitter
    const sendAsNew = submitter instanceof HTMLButtonElement && submitter.value === 'new'
    try {
      stageSend(sceneName, draft, sendAsNew ? null : (received?.edit ?? null))
      setSendError(null)
    } catch {
      event.preventDefault()
      setSendError('storage')
    }
  }

  function editValue(track: Track, atMs: number, value: Values[Track]) {
    try {
      setDraft(setKey(draft, track, atMs, atMs, value))
      setKeyError('')
      if (cursor !== atMs) seek(atMs)
    } catch (error) {
      setKeyError(error instanceof SceneCueLimitError ? cueLimitMessage : t('キーを変更できません。'))
    }
  }

  const addKey = useCallback(
    (track: Track, atMs: number) => {
      const value = timeline.at(atMs).values[track]
      try {
        setDraft(setKey(draft, track, null, atMs, value === undefined ? defaultValues[track] : value))
        select({ kind: 'key', track, atMs })
      } catch (error) {
        setKeyError(
          error instanceof SceneCueLimitError
            ? cueLimitMessage
            : t('キーを追加できません。編集カーソルを空いている時刻に移動してください。')
        )
      }
    },
    [cueLimitMessage, draft, select, t, timeline]
  )

  function removeKey(track: Track, atMs: number) {
    try {
      setDraft(deleteKey(draft, track, atMs))
      select({ kind: 'track', track })
    } catch (error) {
      setKeyError(error instanceof SceneCueLimitError ? cueLimitMessage : t('キーを削除できません。'))
    }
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
          <h1>Scene Studio</h1>
          {received ? (
            <span className="scene-studio-received-name" title={received.name}>
              {t('「{name}」を編集中', { name: received.name })}
            </span>
          ) : (
            <label className="scene-studio-field scene-studio-samples">
              <span>{t('サンプル')}</span>
              <select value={sampleId} onChange={(event) => changeSample(event.currentTarget.value)}>
                {samples.map(({ id, label }) => (
                  <option key={id} value={id}>
                    {t(label)}
                  </option>
                ))}
              </select>
            </label>
          )}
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
            onAdd={addKey}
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
            {selection.kind === 'key' && optionTrack && (
              <label className="scene-studio-field">
                <span>{t(trackLabels[optionTrack])}</span>
                <select
                  value={selectedCue?.[optionTrack] ?? 'none'}
                  onChange={(event) => {
                    const option = options[optionTrack].find(
                      (choice) => (choice.value ?? 'none') === event.currentTarget.value
                    )
                    if (option) editValue(optionTrack, selection.atMs, option.value)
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
                key={`${sampleId}:${selection.atMs}`}
                value={selectedCue.hands}
                onChange={(value) => editValue('hands', selection.atMs, value)}
              />
            )}
            {selection.kind === 'key' && selection.track === 'neck' && selectedCue?.neck !== undefined && (
              <NeckField
                key={`${sampleId}:${selection.atMs}`}
                value={selectedCue.neck}
                onChange={(value) => editValue('neck', selection.atMs, value)}
              />
            )}
            {selectedTrack ? (
              <div className="scene-studio-key-actions">
                <Button type="button" size="sm" variant="outline" onClick={() => addKey(selectedTrack, cursor)}>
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
            '目盛りでプレビューを確認できます。レーンをダブルクリックするとキーを追加できます。キーやグループの移動はドラッグか時刻欄で行います。'
          )}
        </p>
      </section>

      <section className="scene-studio-panel" aria-labelledby="scene-transfer-heading">
        <div className="scene-studio-panel-title">
          <h2 id="scene-transfer-heading">{t('ブロックエディターで使う')}</h2>
        </div>
        <form className="scene-studio-transfer-body" action="../editor/" method="get" onSubmit={sendScene}>
          <input type="hidden" name="scene" value="send" />
          <div className="scene-studio-transfer-fields">
            <label className="scene-studio-field">
              <span>{t('シーン名')}</span>
              <input
                ref={nameInput}
                value={name}
                aria-invalid={sendError === 'name'}
                aria-describedby={sendError === 'name' ? 'scene-studio-transfer-error' : undefined}
                onChange={(event) => {
                  setName(event.currentTarget.value)
                  setSendError(null)
                }}
              />
            </label>
            <div className="scene-studio-transfer-actions">
              {received && (
                <a className={buttonVariants({ variant: 'outline', size: 'lg' })} href="../editor/">
                  {t('ブロックエディターに戻る')}
                </a>
              )}
              <Button type="submit" size="lg" disabled={hasUnappliedDraft}>
                {t(received?.edit ? 'シーンを更新' : 'ブロックエディターに送る')}
              </Button>
              {received?.mode === 'retry' && received.edit && (
                <Button type="submit" value="new" variant="outline" size="lg" disabled={hasUnappliedDraft}>
                  {t('新しいシーンとして送る')}
                </Button>
              )}
            </div>
          </div>
          {hasUnappliedDraft && (
            <p className="scene-studio-help">{t('時刻と長さの変更を適用してから送信してください。')}</p>
          )}
          {sendError && (
            <p id="scene-studio-transfer-error" role="alert" className="scene-studio-error">
              {t(
                sendError === 'name'
                  ? 'シーン名は 1〜64 文字で入力してください。'
                  : 'シーンを送信できませんでした。もう一度試してください。'
              )}
            </p>
          )}
        </form>
      </section>

      <section className="scene-studio-panel scene-studio-export" aria-labelledby="scene-export-heading">
        <div className="scene-studio-panel-title">
          <h2 id="scene-export-heading">{t('MOD コード')}</h2>
        </div>
        <div className="scene-studio-export-body">
          <p className="scene-studio-help">
            {hasUnappliedDraft
              ? t('時刻と長さの変更を適用してからビルド・コピーしてください。')
              : hasGestures
                ? t('小道具アニメーションにはレイヤー描画に対応した Host と、MOD に同梱するマスク素材が必要です。')
                : t('コピーしたコードを Host API 9 の MOD の mod.ts に貼り付けます。')}
          </p>
          {hasGestures && (
            <p className="scene-studio-help scene-studio-export-assets">
              <a className="scene-studio-download" href="./hand-props.zip" download>
                {t('小道具のマスク素材をダウンロード')}
              </a>{' '}
              {t(
                'ZIP を firmware/mods/examples/my-scene/ に展開し、manifest.json と同じ場所にコードを mod.ts として保存します。'
              )}
            </p>
          )}
          {hasNeck && (
            <p className="scene-studio-help">
              {t(
                '首のキーを含む MOD を実機で実行すると、機種の可動範囲内で首が動きます。Scene Studio はシミュレーター内で動作します。'
              )}
            </p>
          )}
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
