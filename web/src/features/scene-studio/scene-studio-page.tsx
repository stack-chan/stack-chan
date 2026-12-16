import { Minus, Plus } from 'lucide-react'
import { useCallback, useEffect, useLayoutEffect, useMemo, useRef, useState, type FocusEvent } from 'react'

import { useI18n } from '@/app/i18n-provider'
import { Button, buttonVariants } from '@/components/ui/button'

import { indexTimeline } from './model'
import { SceneInspector, cueLimitMessage, useDescribeSceneValue } from './scene-inspector'
import { ScenePreview, type ScenePreviewController } from './scene-preview'
import { SceneStudioToolbar } from './scene-studio-toolbar'
import { SceneTimeline, type KeySelection, type Selection } from './scene-timeline'
import { registerSceneTools } from './scene-tools'
import { readStudioScene, useSceneDocument, type ReceivedScene } from './use-scene-document'
import { ScenePlaybackPosition, useScenePlayback } from './use-scene-playback'

const zoomLevels = [1, 1.5, 2, 3, 4] as const

export function SceneStudioPage() {
  const { t } = useI18n()
  const [received] = useState(readStudioScene)

  if (received === 'missing') {
    return (
      <div className="scene-studio">
        <section className="scene-studio-panel scene-studio-missing" aria-labelledby="scene-studio-heading">
          <h1 id="scene-studio-heading">Scene Studio</h1>
          <p role="alert" className="scene-studio-error">
            {t('シーンを開けませんでした。ブロックエディターから開き直してください。')}
          </p>
          <a className={buttonVariants({ variant: 'outline' })} href="../editor/">
            {t('ブロックエディターに戻る')}
          </a>
        </section>
      </div>
    )
  }
  return <SceneStudioEditor received={received} />
}

function SceneStudioEditor({ received }: { received: ReceivedScene | null }) {
  const { t } = useI18n()
  const scene = useSceneDocument(received)
  const { addKey, commitPending, cursor, cursorRequest, draft, move, pendingValid, seek, select, selection } = scene
  const playback = useScenePlayback()
  const sceneRef = useRef(scene)
  const previewRef = useRef<ScenePreviewController>(null)
  const studioRef = useRef<HTMLDivElement>(null)
  const describeValue = useDescribeSceneValue()
  const [zoomIndex, setZoomIndex] = useState(0)
  const [inspectorExpanded, setInspectorExpanded] = useState(false)
  const [inspectorReveal, setInspectorReveal] = useState(0)
  const pinned = useRef<HTMLDivElement>(null)
  const timeline = useMemo(() => indexTimeline(draft), [draft])
  const values = useMemo(() => timeline.at(cursor).values, [cursor, timeline])
  // Re-seeking the same time should also restore that frame after the MOD finishes.
  const previewCursor = useMemo(() => {
    const positionMs = Math.min(cursorRequest.atMs, draft.durationMs)
    return { positionMs, frame: timeline.at(positionMs).frame }
  }, [cursorRequest, draft.durationMs, timeline])

  useLayoutEffect(() => {
    sceneRef.current = scene
  }, [scene])

  useEffect(() => {
    const lifetime = new AbortController()
    void registerSceneTools(
      {
        scene: () => sceneRef.current,
        preview: () => previewRef.current,
        playback,
        hasPendingPoseInput: () => Boolean(studioRef.current?.querySelector('[data-scene-pose-editing]')),
      },
      lifetime.signal
    )
    return () => lifetime.abort()
  }, [playback])

  useLayoutEffect(() => {
    const panel = pinned.current
    if (!panel || typeof ResizeObserver === 'undefined') return

    const root = document.documentElement
    function updateScrollPadding() {
      if (!panel) return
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

  useLayoutEffect(() => {
    if (!inspectorExpanded || !inspectorReveal) return
    const inspector = document.getElementById('scene-inspector-fields')
    if (!window.matchMedia?.('(max-width: 52.99rem)').matches) {
      if (inspector?.parentElement) inspector.parentElement.scrollTop = 0
      return
    }
    const frame = requestAnimationFrame(() => {
      const control = inspector?.querySelector('[data-inspector-value]') ?? inspector?.firstElementChild
      if (!control) return
      const bottom = control.getBoundingClientRect().bottom
      if (bottom > window.innerHeight - 12) window.scrollBy({ top: bottom - window.innerHeight + 12 })
    })
    return () => cancelAnimationFrame(frame)
  }, [inspectorExpanded, inspectorReveal])

  const revealInspector = useCallback(() => {
    setInspectorExpanded(true)
    setInspectorReveal((count) => count + 1)
  }, [])
  const selectKey = useCallback(
    (next: Selection) => {
      if (select(next)) revealInspector()
    },
    [revealInspector, select]
  )
  const addTrackKey = useCallback(
    (track: Parameters<typeof addKey>[0], atMs: number) => {
      if (addKey(track, atMs)) revealInspector()
    },
    [addKey, revealInspector]
  )
  const moveKey = useCallback(
    (source: KeySelection, atMs: number) => {
      const focused = document.activeElement
      // Pointer capture leaves a numeric pose control focused until the selected marker moves.
      if (focused instanceof HTMLInputElement && focused.closest('#scene-inspector-fields')) focused.blur()
      if (move(source, atMs)) revealInspector()
    },
    [move, revealInspector]
  )
  const preparePlay = useCallback(() => commitPending()?.draft ?? null, [commitPending])

  function revealFocusedControl(event: FocusEvent<HTMLDivElement>) {
    const panel = pinned.current
    if (!panel?.offsetHeight || panel.contains(event.target) || !event.currentTarget.contains(event.target)) return
    const obstruction = panel.getBoundingClientRect().bottom + 6
    const bounds = event.target.getBoundingClientRect()
    const viewportBottom = window.innerHeight - 6
    if (bounds.top < obstruction) window.scrollBy({ top: bounds.top - obstruction })
    else if (bounds.bottom > viewportBottom && bounds.height < viewportBottom - obstruction) {
      window.scrollBy({ top: bounds.bottom - viewportBottom })
    }
  }

  const zoom = zoomLevels[zoomIndex]
  return (
    <div className="scene-studio" ref={studioRef} onFocusCapture={revealFocusedControl}>
      <div className="scene-studio-pinned" ref={pinned}>
        <SceneStudioToolbar scene={scene} received={received} />
        <section className="scene-studio-preview-panel scene-studio-panel" aria-labelledby="scene-preview-heading">
          <div className="scene-studio-preview-title">
            <h2 id="scene-preview-heading">{t('WASM シミュレーター')}</h2>
            <div className="scene-studio-readout">
              <ScenePlaybackPosition playback={playback} cursor={cursor} durationMs={draft.durationMs} />
            </div>
          </div>
          <ScenePreview
            controllerRef={previewRef}
            draft={draft}
            cursor={previewCursor}
            playback={playback}
            disabled={!pendingValid}
            onPreparePlay={preparePlay}
          />
        </section>
      </div>

      <section className="scene-studio-panel" aria-labelledby="scene-timeline-heading">
        <div className="scene-studio-timeline-toolbar">
          <div className="scene-studio-timeline-title">
            <h2 id="scene-timeline-heading">{t('タイムライン')}</h2>
            <span>
              {t('編集カーソル')} <b>{(cursor / 1000).toFixed(3)} s</b>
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
            <form
              className="scene-studio-inline-form"
              noValidate
              onSubmit={(event) => {
                event.preventDefault()
                scene.applyDuration()
              }}
            >
              <label>
                <span>{t('長さ（ms）')}</span>
                <input
                  className="scene-studio-length"
                  type="number"
                  min={1}
                  max={600000}
                  step={1}
                  inputMode="numeric"
                  value={scene.durationValue}
                  aria-invalid={Boolean(scene.durationError)}
                  aria-describedby={scene.durationError ? 'scene-duration-error' : undefined}
                  onChange={(event) => scene.setDurationDraft(event.currentTarget.value)}
                />
              </label>
              <Button type="submit" size="sm" variant="outline">
                {t('長さを適用')}
              </Button>
            </form>
            {scene.hasUnappliedDraft && (
              <Button type="button" size="sm" variant="ghost" onClick={() => scene.cancelPending()}>
                {t('入力を取り消す')}
              </Button>
            )}
          </div>
          {scene.durationError && (
            <p role="alert" id="scene-duration-error" className="scene-studio-error">
              {t(
                scene.durationError === 'limit'
                  ? cueLimitMessage
                  : '最後のキーより後の時刻を 1〜600000 ms の整数で指定してください。'
              )}
            </p>
          )}
          {!pendingValid && (
            <p className="scene-studio-help scene-studio-pending-hint">
              {t('時刻と長さの変更を適用するか取り消してください。')}
            </p>
          )}
        </div>
        <div className="scene-studio-timeline-workspace">
          <SceneTimeline
            draft={draft}
            cursor={cursor}
            timeline={timeline}
            playback={playback}
            zoom={zoom}
            selection={selection}
            values={values}
            describeValue={describeValue}
            onSeek={seek}
            onAdd={addTrackKey}
            onSelect={selectKey}
            onMove={moveKey}
          />
          <SceneInspector
            scene={scene}
            expanded={inspectorExpanded}
            onToggle={() => {
              if (inspectorExpanded) setInspectorExpanded(false)
              else revealInspector()
            }}
          />
        </div>
        <p className="scene-studio-editor-hint">
          {t(
            '目盛りでプレビューを確認できます。レーンをダブルクリックするとキーを追加できます。キーやグループの移動はドラッグか時刻欄で行います。'
          )}
        </p>
      </section>
    </div>
  )
}
