import {
  memo,
  useCallback,
  useEffect,
  useLayoutEffect,
  useMemo,
  useRef,
  useState,
  type FocusEvent,
  type MouseEvent,
  type PointerEvent,
} from 'react'

import { useI18n } from '@/app/i18n-provider'
import { type Draft, type Track, type Values } from './model'
import { nearestKeyTime, snapKeyTime } from './timeline-geometry'

export const tracks = ['expression', 'hands', 'prop', 'effect'] as const satisfies readonly Track[]
export const trackLabels: Record<Track, string> = {
  expression: '表情',
  hands: '手のポーズ',
  prop: '小道具',
  effect: 'エフェクト',
}

export type KeySelection = { kind: 'key'; track: Track; atMs: number } | { kind: 'group'; atMs: number }
export type Selection = KeySelection | { kind: 'track'; track: Track }

type TimelineProps = {
  draft: Draft
  cursor: number
  playbackPosition?: number
  zoom: number
  selection: Selection
  values: Partial<Values>
  describeValue: (track: Track, value: Values[Track] | undefined) => string
  onSeek: (atMs: number) => void
  onSelect: (selection: Selection) => void
  onMove: (selection: KeySelection, atMs: number) => void
}

type MarkerLaneProps = {
  track?: Track
  times: readonly number[]
  selectedTime?: number
  durationMs: number
  snapStep: number
  onSelect: TimelineProps['onSelect']
  onMove: TimelineProps['onMove']
  onBlocked: (atMs: number) => void
  onCapture: (pointerId: number, captured: boolean) => void
}

type Drag = { pointerId: number; sourceTime: number; startX: number; grabOffset: number; moved: boolean }
type DragTarget = { atMs: number; occupied: boolean }

const position = (time: number, durationMs: number) => `${(time / durationMs) * 100}%`

function rulerMarks(durationMs: number, zoom: number) {
  const target = durationMs / (5 * zoom)
  const magnitude = Math.max(1, 10 ** Math.floor(Math.log10(target)))
  const step = (target <= magnitude ? 1 : target <= 2 * magnitude ? 2 : target <= 5 * magnitude ? 5 : 10) * magnitude
  const ticks = [0]
  for (let atMs = step; atMs < durationMs - step * 0.4; atMs += step) ticks.push(atMs)
  return { ticks: [...ticks, durationMs], snapStep: Math.max(1, Math.floor(step / 20)) }
}

const MarkerLane = memo(function MarkerLane({
  track,
  times,
  selectedTime,
  durationMs,
  snapStep,
  onSelect,
  onMove,
  onBlocked,
  onCapture,
}: MarkerLaneProps) {
  const { t } = useI18n()
  const lane = useRef<HTMLDivElement>(null)
  const drag = useRef<Drag | null>(null)
  const [target, setTarget] = useState<DragTarget | null>(null)
  const dragging = target !== null
  const buttons = useMemo(
    () =>
      times.map((time) => {
        const label = track
          ? t('{track}・{time} ms', { track: t(trackLabels[track]), time })
          : t('時刻グループ {time} ms', { time })
        return (
          <button
            key={time}
            className={`scene-studio-marker ${track ? 'scene-studio-key-marker' : 'scene-studio-group-marker'}`}
            type="button"
            aria-label={label}
            aria-pressed={selectedTime === time}
            data-track={track}
            data-at-ms={time}
            style={{ left: position(time, durationMs) }}
          />
        )
      }),
    [times, track, selectedTime, durationMs, t]
  )

  function selectionAt(atMs: number): KeySelection {
    return track ? { kind: 'key', track, atMs } : { kind: 'group', atMs }
  }

  const cancelDrag = useCallback(() => {
    const active = drag.current
    if (!active) return
    drag.current = null
    setTarget(null)
    onCapture(active.pointerId, false)
    if (lane.current?.hasPointerCapture(active.pointerId)) lane.current.releasePointerCapture(active.pointerId)
  }, [onCapture])

  useLayoutEffect(() => {
    cancelDrag()
  }, [times, durationMs, snapStep, cancelDrag])

  useEffect(() => {
    if (!dragging) return
    function onEscape(event: KeyboardEvent) {
      if (event.key !== 'Escape') return
      event.preventDefault()
      cancelDrag()
    }
    window.addEventListener('keydown', onEscape)
    return () => window.removeEventListener('keydown', onEscape)
  }, [dragging, cancelDrag])

  function startDrag(event: PointerEvent<HTMLDivElement>) {
    const inset = event.currentTarget
    if (
      drag.current ||
      event.isPrimary === false ||
      event.button !== 0 ||
      !(event.target instanceof HTMLButtonElement) ||
      typeof inset.setPointerCapture !== 'function'
    ) {
      return
    }
    const { left, width } = inset.getBoundingClientRect()
    if (!width) return
    // Large button hit areas help touch and keyboard focus. Their stacking order
    // must not decide which of two nearby keys a pointer selects.
    const sourceTime = nearestKeyTime(times, ((event.clientX - left) / width) * durationMs)
    if (sourceTime === undefined) return
    event.preventDefault()
    inset.setPointerCapture(event.pointerId)
    drag.current = {
      pointerId: event.pointerId,
      sourceTime,
      startX: event.clientX,
      grabOffset: event.clientX - (left + (sourceTime / durationMs) * width),
      moved: false,
    }
    onCapture(event.pointerId, true)
  }

  function destination(event: PointerEvent<HTMLDivElement>, active: Drag): DragTarget {
    const { left, width } = event.currentTarget.getBoundingClientRect()
    const rawTime = ((event.clientX - left - active.grabOffset) / width) * durationMs
    const atMs =
      Math.abs(rawTime - active.sourceTime) < 1 ? active.sourceTime : snapKeyTime(rawTime, durationMs, snapStep)
    return { atMs, occupied: atMs !== active.sourceTime && nearestKeyTime(times, atMs) === atMs }
  }

  function updateDrag(event: PointerEvent<HTMLDivElement>) {
    const active = drag.current
    if (!active || event.pointerId !== active.pointerId) return
    if (!active.moved && Math.abs(event.clientX - active.startX) < 4) return
    active.moved = true
    const next = destination(event, active)
    setTarget((previous) => (previous?.atMs === next.atMs && previous.occupied === next.occupied ? previous : next))
  }

  function finishDrag(event: PointerEvent<HTMLDivElement>) {
    const active = drag.current
    if (!active || event.pointerId !== active.pointerId) return
    const next = target
    cancelDrag()
    if (next?.occupied) {
      onBlocked(next.atMs)
    } else if (next && next.atMs !== active.sourceTime) {
      onMove(selectionAt(active.sourceTime), next.atMs)
    } else {
      const marker = event.currentTarget.querySelector<HTMLButtonElement>(`[data-at-ms="${active.sourceTime}"]`)
      marker?.focus({ preventScroll: true })
      onSelect(selectionAt(active.sourceTime))
    }
  }

  function activateMarker(event: MouseEvent<HTMLDivElement>) {
    // Keyboard and assistive technology activate the exact focused button.
    // Physical pointers were handled above unless pointer capture is unavailable.
    if (
      event.detail !== 0 &&
      typeof event.currentTarget.setPointerCapture === 'function' &&
      event.currentTarget.getBoundingClientRect().width
    ) {
      return
    }
    if (event.target instanceof HTMLButtonElement && event.target.dataset.atMs !== undefined) {
      onSelect(selectionAt(Number(event.target.dataset.atMs)))
    }
  }

  function cancelPointer(event: PointerEvent<HTMLDivElement>) {
    if (event.pointerId === drag.current?.pointerId) cancelDrag()
  }

  return (
    <div className={`scene-studio-lane${track ? '' : ' scene-studio-groups'}`}>
      <div
        ref={lane}
        className="scene-studio-lane-inset"
        data-dragging={dragging || undefined}
        onClick={activateMarker}
        onPointerDown={startDrag}
        onPointerMove={updateDrag}
        onPointerUp={finishDrag}
        onPointerCancel={cancelPointer}
        onLostPointerCapture={(event) => {
          if (event.target === event.currentTarget && !event.currentTarget.hasPointerCapture(event.pointerId)) {
            cancelPointer(event)
          }
        }}
      >
        {buttons}
        {target && (
          <span className="scene-studio-drag-target" data-occupied={target.occupied} aria-hidden="true">
            <span className="scene-studio-drag-line" style={{ left: position(target.atMs, durationMs) }} />
            <span
              className="scene-studio-drag-time"
              style={{ left: `clamp(3rem, ${position(target.atMs, durationMs)}, calc(100% - 3rem))` }}
            >
              {target.atMs} ms{target.occupied && ` · ${t('使用中')}`}
            </span>
          </span>
        )}
      </div>
    </div>
  )
})

export function SceneTimeline({
  draft,
  cursor,
  playbackPosition,
  zoom,
  selection,
  values,
  describeValue,
  onSeek,
  onSelect,
  onMove,
}: TimelineProps) {
  const { t } = useI18n()
  const scroll = useRef<HTMLDivElement>(null)
  const rulerLabel = useRef<HTMLSpanElement>(null)
  const rulerInset = useRef<HTMLDivElement>(null)
  const capturedPointers = useRef(new Set<number>())
  const restoreCursor = useRef(false)
  const playing = playbackPosition !== undefined
  const previous = useRef({ cursor, zoom, selection, durationMs: draft.durationMs, playing })
  const [capturing, setCapturing] = useState(false)
  const [blocked, setBlocked] = useState<{ atMs: number; draft: Draft; selection: Selection } | null>(null)
  const { ticks, snapStep } = useMemo(() => rulerMarks(draft.durationMs, zoom), [draft.durationMs, zoom])
  const cueTimes = useMemo(() => {
    const group: number[] = []
    const keys: Record<Track, number[]> = { expression: [], hands: [], prop: [], effect: [] }
    for (const cue of draft.cues) {
      group.push(cue.atMs)
      for (const track of tracks) if (cue[track] !== undefined) keys[track].push(cue.atMs)
    }
    return { group, keys }
  }, [draft.cues])
  const gridLines = useMemo(
    () =>
      ticks.map((time) => (
        <span className="scene-studio-grid-line" key={time} style={{ left: position(time, draft.durationMs) }} />
      )),
    [ticks, draft.durationMs]
  )
  const showBlocked = useCallback((atMs: number) => setBlocked({ atMs, draft, selection }), [draft, selection])
  const trackCapture = useCallback((pointerId: number, captured: boolean) => {
    if (captured) capturedPointers.current.add(pointerId)
    else capturedPointers.current.delete(pointerId)
    setCapturing(capturedPointers.current.size > 0)
  }, [])

  const reveal = useCallback(
    (time: number, center = false) => {
      const viewport = scroll.current
      const label = rulerLabel.current
      const inset = rulerInset.current
      if (!viewport || !label || !inset) return
      const bounds = viewport.getBoundingClientRect()
      const laneBounds = inset.getBoundingClientRect()
      const x = laneBounds.left + (time / draft.durationMs) * laneBounds.width
      const leftEdge = bounds.left + label.offsetWidth + 12
      const rightEdge = bounds.left + viewport.clientWidth - 12
      if (center) viewport.scrollLeft += x - (leftEdge + rightEdge) / 2
      else if (x < leftEdge) viewport.scrollLeft += x - leftEdge
      else if (x > rightEdge) viewport.scrollLeft += x - rightEdge
    },
    [draft.durationMs]
  )

  useLayoutEffect(() => {
    const before = previous.current
    previous.current = { cursor, zoom, selection, durationMs: draft.durationMs, playing }
    const hasCapture = capturedPointers.current.size > 0
    if (before.playing && !playing) restoreCursor.current = true
    if (zoom !== before.zoom) reveal(cursor, true)
    else if (cursor !== before.cursor || draft.durationMs !== before.durationMs) reveal(cursor)
    else if (selection !== before.selection && selection.kind !== 'track') reveal(selection.atMs)
    else if (restoreCursor.current && !hasCapture && !playing) {
      const focused = document.activeElement
      const focusedMarker =
        focused instanceof HTMLButtonElement && focused.dataset.atMs !== undefined && scroll.current?.contains(focused)
      if (!focusedMarker) reveal(cursor)
    }
    if (!hasCapture || playing) restoreCursor.current = false
  }, [capturing, cursor, draft.durationMs, playing, reveal, selection, zoom])

  useEffect(() => {
    const panel = scroll.current?.closest('.scene-studio-panel')
    if (playbackPosition !== undefined && !capturedPointers.current.size && !panel?.contains(document.activeElement)) {
      reveal(playbackPosition)
    }
  }, [playbackPosition, reveal])

  function revealFocusedMarker(event: FocusEvent<HTMLDivElement>) {
    const time = event.target.dataset.atMs
    if (time !== undefined) reveal(Number(time))
  }

  const rejectedTime = blocked?.draft === draft && blocked.selection === selection ? blocked.atMs : undefined
  return (
    <div className="scene-studio-timeline-view">
      <div
        ref={scroll}
        className="scene-studio-timeline-scroll"
        role="region"
        aria-label={t('タイムライン')}
        tabIndex={0}
        onFocusCapture={revealFocusedMarker}
        onPointerDownCapture={() => setBlocked(null)}
        onKeyDownCapture={() => setBlocked(null)}
      >
        <div className="scene-studio-timeline-grid" style={{ width: `${zoom * 100}%` }}>
          <span ref={rulerLabel} className="scene-studio-timeline-label scene-studio-ruler-label">
            {t('時刻')}
          </span>
          <div className="scene-studio-lane scene-studio-ruler">
            <div ref={rulerInset} className="scene-studio-lane-inset">
              <div className="scene-studio-ticks" aria-hidden="true">
                {ticks.map((time) => (
                  <span key={time} style={{ left: position(time, draft.durationMs) }}>
                    {time / 1000} s
                  </span>
                ))}
              </div>
              <input
                type="range"
                min={0}
                max={draft.durationMs}
                step={1}
                value={cursor}
                aria-label={t('編集カーソル')}
                aria-valuetext={`${cursor} ms`}
                onChange={(event) => onSeek(Number(event.currentTarget.value))}
              />
            </div>
          </div>

          <span className="scene-studio-timeline-label scene-studio-group-label">{t('時刻グループ')}</span>
          <MarkerLane
            times={cueTimes.group}
            selectedTime={selection.kind === 'group' ? selection.atMs : undefined}
            durationMs={draft.durationMs}
            snapStep={snapStep}
            onSelect={onSelect}
            onMove={onMove}
            onBlocked={showBlocked}
            onCapture={trackCapture}
          />

          {tracks.map((track) => (
            <div className="scene-studio-track" data-track={track} key={track}>
              <button
                type="button"
                className="scene-studio-timeline-label scene-studio-track-label"
                aria-pressed={selection.kind !== 'group' && selection.track === track}
                aria-label={t('{track} トラック', { track: t(trackLabels[track]) })}
                onClick={() => onSelect({ kind: 'track', track })}
              >
                <span>{t(trackLabels[track])}</span>
                <small>{describeValue(track, values[track])}</small>
              </button>
              <MarkerLane
                track={track}
                times={cueTimes.keys[track]}
                selectedTime={selection.kind === 'key' && selection.track === track ? selection.atMs : undefined}
                durationMs={draft.durationMs}
                snapStep={snapStep}
                onSelect={onSelect}
                onMove={onMove}
                onBlocked={showBlocked}
                onCapture={trackCapture}
              />
            </div>
          ))}

          <div className="scene-studio-playhead-area" aria-hidden="true">
            <div className="scene-studio-lane-inset">
              {gridLines}
              <span className="scene-studio-playhead" style={{ left: position(cursor, draft.durationMs) }} />
              {playbackPosition !== undefined && (
                <span
                  className="scene-studio-playhead scene-studio-playback-head"
                  style={{ left: position(playbackPosition, draft.durationMs) }}
                />
              )}
            </div>
          </div>
        </div>
      </div>
      {rejectedTime !== undefined && (
        <p role="status" className="scene-studio-drag-notice scene-studio-error">
          {rejectedTime} ms · {t('使用中')}
        </p>
      )}
    </div>
  )
}
