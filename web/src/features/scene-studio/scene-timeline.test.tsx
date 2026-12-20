import { act, fireEvent, render, screen } from '@testing-library/react'
import { describe, expect, it, vi } from 'vitest'
import { I18nProvider } from '@/app/i18n-provider'
import { indexTimeline, sample, type Track, type Values } from './model'
import { SceneTimeline } from './scene-timeline'
import { createScenePlayback } from './use-scene-playback'

function mountTimeline() {
  const selection = { kind: 'key', track: 'expression', atMs: 0 } as const
  const noop = () => {}
  const playback = createScenePlayback()
  const indexed = indexTimeline(sample)
  const describeValue = vi.fn((track: Track, values: Partial<Values>) => String(values[track] ?? ''))
  function timeline() {
    return (
      <I18nProvider>
        <SceneTimeline
          draft={sample}
          cursor={0}
          playback={playback}
          timeline={indexed}
          zoom={4}
          selection={selection}
          values={indexed.at(0).values}
          describeValue={describeValue}
          onSeek={noop}
          onAdd={noop}
          onSelect={noop}
          onMove={noop}
        />
      </I18nProvider>
    )
  }

  const { container } = render(timeline())
  const viewport = screen.getByRole('region')
  const label = container.querySelector<HTMLElement>('.scene-studio-ruler-label')!
  const ruler = container.querySelector<HTMLElement>('.scene-studio-ruler .scene-studio-lane-inset')!
  vi.spyOn(viewport, 'clientWidth', 'get').mockReturnValue(400)
  vi.spyOn(viewport, 'getBoundingClientRect').mockReturnValue(new DOMRect(0, 0, 400, 200))
  vi.spyOn(label, 'offsetWidth', 'get').mockReturnValue(100)
  vi.spyOn(ruler, 'getBoundingClientRect').mockImplementation(() => new DOMRect(120 - viewport.scrollLeft, 0, 1000, 32))
  let offset = 0
  Object.defineProperty(viewport, 'scrollLeft', {
    get: () => offset,
    set: (px: number) => (offset = Math.min(760, Math.max(0, px))),
  })

  return {
    container,
    viewport,
    describeValue,
    updatePlayback: (position?: number) => act(() => playback.report(position ?? null, position !== undefined)),
  }
}

describe('timeline scrolling during playback', () => {
  it('advances the playhead without rerendering values between their keys', () => {
    const { container, describeValue, updatePlayback } = mountTimeline()
    const caption = container.querySelector('.scene-studio-marker-caption')
    expect(caption).toHaveTextContent('0 ms · NEUTRAL')
    updatePlayback(1)
    describeValue.mockClear()
    updatePlayback(100)
    updatePlayback(200)
    expect(describeValue).not.toHaveBeenCalled()
    const head = container.querySelector<HTMLElement>('.scene-studio-playback-head')!
    expect(Number.parseFloat(head.style.left)).toBeCloseTo((200 / sample.durationMs) * 100)
    expect(caption).toHaveTextContent('0 ms · NEUTRAL')
    updatePlayback(2000)
    expect(describeValue.mock.calls).toEqual(expect.arrayContaining([['expression', { expression: 'DOUBTFUL' }]]))
  })

  it('reveals the edit cursor when the playback head disappears', () => {
    const { viewport, updatePlayback } = mountTimeline()
    updatePlayback(5000)
    expect(viewport.scrollLeft).toBeGreaterThan(200)
    updatePlayback()
    expect(viewport.scrollLeft).toBeLessThanOrEqual(20)
  })

  it('keeps the keyboard focused key visible when playback finishes', () => {
    const { container, viewport, updatePlayback } = mountTimeline()
    updatePlayback(5000)
    const marker = container.querySelector<HTMLButtonElement>('[data-track="expression"][data-at-ms="4000"]')!
    act(() => marker.focus())
    const focusedOffset = viewport.scrollLeft
    expect(focusedOffset).toBeGreaterThan(200)
    updatePlayback()
    expect(marker).toHaveFocus()
    expect(viewport.scrollLeft).toBe(focusedOffset)
  })

  it('defers returning to the edit cursor until a pointer drag ends', () => {
    const { container, viewport, updatePlayback } = mountTimeline()
    updatePlayback(5000)
    const beforeDrag = viewport.scrollLeft
    const marker = container.querySelector<HTMLButtonElement>('.scene-studio-group-marker[data-at-ms="4000"]')!
    const lane = marker.parentElement!
    const left = 120 - beforeDrag
    vi.spyOn(lane, 'getBoundingClientRect').mockReturnValue(new DOMRect(left, 32, 1000, 32))
    lane.setPointerCapture = vi.fn()
    lane.hasPointerCapture = () => true
    lane.releasePointerCapture = vi.fn()
    const pointer = { pointerId: 1, isPrimary: true, button: 0, clientX: left + (4000 / sample.durationMs) * 1000 }
    fireEvent.pointerDown(marker, pointer)
    updatePlayback(5500)
    expect(viewport.scrollLeft).toBe(beforeDrag)
    fireEvent.pointerMove(lane, { ...pointer, clientX: pointer.clientX + 20 })
    expect(container.querySelector('.scene-studio-drag-time')).toBeVisible()
    updatePlayback()
    expect(viewport.scrollLeft).toBe(beforeDrag)
    fireEvent.keyDown(window, { key: 'Escape' })
    expect(container.querySelector('.scene-studio-drag-time')).toBeNull()
    expect(viewport.scrollLeft).toBeLessThanOrEqual(20)
  })
})
