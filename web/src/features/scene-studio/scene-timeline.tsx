import { useEffect, useRef, type FocusEvent } from 'react'

import { useI18n } from '@/app/i18n-provider'
import { type Draft, type Track, type Values } from './model'

export const tracks = ['expression', 'hands', 'prop', 'effect'] as const satisfies readonly Track[]
export const trackLabels: Record<Track, string> = {
  expression: '表情',
  hands: '手のポーズ',
  prop: '小道具',
  effect: 'エフェクト',
}

export type Selection =
  { kind: 'key'; track: Track; atMs: number } | { kind: 'group'; atMs: number } | { kind: 'track'; track: Track }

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
}

function rulerTicks(durationMs: number, zoom: number) {
  const target = durationMs / (5 * zoom)
  const magnitude = Math.max(1, 10 ** Math.floor(Math.log10(target)))
  const step = (target <= magnitude ? 1 : target <= 2 * magnitude ? 2 : target <= 5 * magnitude ? 5 : 10) * magnitude
  const ticks = [0]
  for (let atMs = step; atMs < durationMs - step * 0.4; atMs += step) ticks.push(atMs)
  return [...ticks, durationMs]
}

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
}: TimelineProps) {
  const { t } = useI18n()
  const scroll = useRef<HTMLDivElement>(null)
  const playbackHead = useRef<HTMLSpanElement>(null)

  useEffect(() => {
    const viewport = scroll.current
    const head = playbackHead.current
    const label = viewport?.querySelector('.scene-studio-timeline-label')
    if (!viewport || !head || !label || viewport.contains(document.activeElement)) return
    const bounds = viewport.getBoundingClientRect()
    const x = head.getBoundingClientRect().left
    const leftEdge = bounds.left + label.getBoundingClientRect().width + 12
    const rightEdge = bounds.right - 12
    if (x < leftEdge) viewport.scrollLeft += x - leftEdge
    if (x > rightEdge) viewport.scrollLeft += x - rightEdge
  }, [playbackPosition])
  const ticks = rulerTicks(draft.durationMs, zoom)
  const at = (positionMs: number) => `${(positionMs / draft.durationMs) * 100}%`

  function revealFocusedMarker(event: FocusEvent<HTMLDivElement>) {
    if (!event.target.classList.contains('scene-studio-marker')) return
    const viewport = event.currentTarget
    const label = viewport.querySelector('.scene-studio-timeline-label')
    if (!label) return
    const rect = event.target.getBoundingClientRect()
    const bounds = viewport.getBoundingClientRect()
    const leftEdge = bounds.left + label.getBoundingClientRect().width
    if (rect.left < leftEdge) viewport.scrollLeft += rect.left - leftEdge
    if (rect.right > bounds.right) viewport.scrollLeft += rect.right - bounds.right
  }

  return (
    <div
      ref={scroll}
      className="scene-studio-timeline-scroll"
      role="region"
      aria-label={t('タイムライン')}
      tabIndex={0}
      onFocusCapture={revealFocusedMarker}
    >
      <div className="scene-studio-timeline-grid" style={{ width: `${zoom * 100}%` }}>
        <span className="scene-studio-timeline-label scene-studio-ruler-label">{t('時刻')}</span>
        <div className="scene-studio-lane scene-studio-ruler">
          <div className="scene-studio-lane-inset">
            <div className="scene-studio-ticks" aria-hidden="true">
              {ticks.map((time) => (
                <span key={time} style={{ left: at(time) }}>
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
        <div className="scene-studio-lane scene-studio-groups">
          <div className="scene-studio-lane-inset">
            {draft.cues.map((cue) => (
              <button
                key={cue.atMs}
                className="scene-studio-marker scene-studio-group-marker"
                style={{ left: at(cue.atMs) }}
                type="button"
                aria-label={t('時刻グループ {time} ms', { time: cue.atMs })}
                title={t('時刻グループ {time} ms', { time: cue.atMs })}
                aria-pressed={selection.kind === 'group' && selection.atMs === cue.atMs}
                onClick={() => onSelect({ kind: 'group', atMs: cue.atMs })}
              />
            ))}
          </div>
        </div>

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
            <div className="scene-studio-lane">
              <div className="scene-studio-lane-inset">
                {draft.cues.map((cue) => {
                  if (cue[track] === undefined) return null
                  const label = t('{track}・{time} ms', { track: t(trackLabels[track]), time: cue.atMs })
                  return (
                    <button
                      key={cue.atMs}
                      className="scene-studio-marker scene-studio-key-marker"
                      type="button"
                      title={label}
                      aria-label={label}
                      aria-pressed={
                        selection.kind === 'key' && selection.track === track && selection.atMs === cue.atMs
                      }
                      data-track={track}
                      data-at-ms={cue.atMs}
                      style={{ left: at(cue.atMs) }}
                      onClick={() => onSelect({ kind: 'key', track, atMs: cue.atMs })}
                    />
                  )
                })}
              </div>
            </div>
          </div>
        ))}

        <div className="scene-studio-playhead-area" aria-hidden="true">
          <div className="scene-studio-lane-inset">
            {ticks.map((time) => (
              <span className="scene-studio-grid-line" key={time} style={{ left: at(time) }} />
            ))}
            <span className="scene-studio-playhead" style={{ left: at(cursor) }} />
            {playbackPosition !== undefined && (
              <span
                ref={playbackHead}
                className="scene-studio-playhead scene-studio-playback-head"
                style={{ left: at(playbackPosition) }}
              />
            )}
          </div>
        </div>
      </div>
    </div>
  )
}
