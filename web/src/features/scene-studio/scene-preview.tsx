import { Play, Square } from 'lucide-react'
import { memo, type Ref, useEffect, useImperativeHandle, useLayoutEffect, useRef, useState } from 'react'

import { useI18n } from '@/app/i18n-provider'
import { SimulatorViewport } from '@/components/stackchan/simulator-surface'
import { Button } from '@/components/ui/button'
import { previewMod } from '@/domain/scene/compiler'
import type { Draft } from '@/domain/scene/model'
import type { ScenePreviewFrame } from '@/domain/scene/timeline'
import { useSimulatorEngine } from '@/features/simulator/use-simulator-engine'
import { buildJavaScriptMod } from '@/services/mod-builder/mod-build-service'

import type { ScenePlayback } from './use-scene-playback'

type Archive = { name: string; bytes: Uint8Array }
type PreviewPhase = 'idle' | 'building' | 'loading' | 'playing' | 'finished' | 'error'

export type ScenePreviewStatus = {
  phase: PreviewPhase
  archiveName?: string
  error?: string
  canPlay: boolean
  canStop: boolean
}

export type ScenePreviewController = {
  play(): boolean
  stop(): boolean
  invalidate(kind: 'draft' | 'cursor'): void
  getStatus(): ScenePreviewStatus
}

type PreviewState = {
  phase: PreviewPhase
  archiveName?: string
  runError?: string
  startupError?: string
  scrubError?: string
}

type PreviewRun = {
  draft: Draft
  token: string
  archiveName: string
  abort: AbortController
  timer?: ReturnType<typeof setTimeout>
  startedAt?: number
  archiveAssigned?: boolean
  finished: boolean
  installed: boolean
  playing: boolean
  awaitingPrepareCommit: boolean
}

const startTimeoutMs = 30_000
const finishGraceMs = 10_000
let nextPreviewToken = 0

function isBusy(phase: PreviewPhase) {
  return phase === 'building' || phase === 'loading' || phase === 'playing'
}

function stopRun(run: PreviewRun) {
  clearTimeout(run.timer)
  run.abort.abort()
}

export const ScenePreview = memo(function ScenePreview({
  draft,
  cursor,
  playback,
  onPreparePlay,
  disabled,
  controllerRef,
}: {
  draft: Draft
  cursor: { frame: ScenePreviewFrame; positionMs: number }
  playback: ScenePlayback
  onPreparePlay?: () => Draft | null
  disabled: boolean
  controllerRef?: Ref<ScenePreviewController>
}) {
  const { t } = useI18n()
  const active = useRef<PreviewRun | null>(null)
  const lastInteraction = useRef({ draft, cursor })
  const [archive, setArchive] = useState<Archive>()
  const [resettingSimulator, setResettingSimulator] = useState(false)
  const [state, setState] = useState<PreviewState>({ phase: 'idle' })
  const current = useRef(state)
  const phase = state.phase
  const busy = isBusy(phase)

  function updateStatus(update: Partial<PreviewState>) {
    // Browser tool calls can query the transport again before React commits its render.
    const next = { ...current.current, ...update }
    current.current = next
    setState(next)
  }

  const reset = (keepArchive = false) => {
    const run = active.current
    if (run) stopRun(run)
    active.current = null
    if (!keepArchive) {
      if (archive || run?.archiveAssigned) setResettingSimulator(true)
      setArchive(undefined)
    }
    updateStatus({ phase: 'idle', archiveName: undefined, runError: undefined })
    playback.report(null, false)
  }

  function invalidate(kind: 'draft' | 'cursor') {
    if (current.current.scrubError) updateStatus({ scrubError: undefined })
    const run = active.current
    if (kind === 'cursor' && run?.finished && run.installed) {
      if (current.current.phase === 'finished') {
        updateStatus({ phase: 'idle', archiveName: undefined })
        playback.report(null, false)
      }
    } else if (run || current.current.phase === 'error') {
      reset(run?.finished && run.installed)
    }
  }

  const fail = (run: PreviewRun, cause: unknown) => {
    if (active.current !== run) return
    reset()
    updateStatus({ phase: 'error', runError: cause instanceof Error ? cause.message : String(cause) })
  }

  const updatePlayback = (run: PreviewRun) => {
    if (!run.installed || run.startedAt === undefined) return
    if (run.finished) {
      clearTimeout(run.timer)
      updateStatus({ phase: 'finished' })
      playback.report(run.draft.durationMs, false)
      return
    }
    if (run.playing) return
    run.playing = true
    clearTimeout(run.timer)
    run.timer = setTimeout(
      () => fail(run, 'シーンの再生終了を確認できませんでした。'),
      run.draft.durationMs + finishGraceMs
    )
    updateStatus({ phase: 'playing' })
    playback.report(0, true)
  }

  const simulator = useSimulatorEngine({
    persistence: 'session',
    initialMod: archive,
    clearModFrame: true,
    sceneStudio: {
      frame: busy || phase === 'finished' ? undefined : cursor.frame,
      positionMs: cursor.positionMs,
      neckMotion: draft.cues.some((cue) => cue.neck !== undefined),
    },
    onReady: () => {
      setResettingSimulator(false)
      if (current.current.startupError) updateStatus({ startupError: undefined })
    },
    onTrace: (message) => {
      if (!isBusy(current.current.phase)) {
        const scrubFailure = message.match(/\[scene-studio\] scrub failed:\s*([a-z0-9-]+)/i)
        if (scrubFailure) updateStatus({ scrubError: scrubFailure[1] })
      }
      const run = active.current
      if (!run || run.finished || archive?.name !== run.archiveName) return

      // The browser bridge can coalesce several trace writes into one message.
      const prefix = `[scene-studio:${run.token}]`
      const errorAt = message.indexOf(`${prefix} error `)
      if (errorAt !== -1) {
        const code = message.slice(errorAt + prefix.length + 7).match(/^[a-z0-9-]+/i)?.[0]
        fail(run, code ?? 'scene-error')
        return
      }
      if (run.startedAt === undefined && message.includes(`${prefix} started`)) {
        run.startedAt = performance.now()
      }
      if (run.startedAt !== undefined && message.includes(`${prefix} finished`)) {
        run.finished = true
      }
      updatePlayback(run)
    },
    onError: (cause) => {
      const run = active.current
      if (run && archive?.name === run.archiveName) fail(run, cause)
      else {
        setResettingSimulator(false)
        updateStatus({ startupError: cause instanceof Error ? cause.message : String(cause) })
      }
    },
  })

  useLayoutEffect(() => {
    const previous = lastInteraction.current
    lastInteraction.current = { draft, cursor }
    const run = active.current
    // The play button may apply pending edits before starting. Accept that one commit
    // even when it only normalizes a time field and leaves the draft unchanged.
    if (run?.awaitingPrepareCommit && run.draft === draft) {
      run.awaitingPrepareCommit = false
      return
    }
    if (previous.draft !== draft) invalidate('draft')
    else if (previous.cursor !== cursor) invalidate('cursor')
  }, [cursor, draft, phase])

  useLayoutEffect(() => {
    const run = active.current
    if (!run || archive?.name !== run.archiveName) return
    const { result, installedMod } = simulator.modState
    if (result.status === 'error' && installedMod?.name === run.archiveName) {
      fail(run, result.error ?? 'MOD archive installation failed')
    } else if (result.status === 'installed' && result.name === run.archiveName && !run.installed) {
      run.installed = true
      updateStatus({ archiveName: result.name })
      updatePlayback(run)
    }
  }, [archive, simulator.modState])

  useEffect(() => {
    if (phase !== 'playing') return
    const run = active.current
    const startedAt = run?.startedAt
    if (!run || startedAt === undefined) return
    let frame = 0
    const tick = (now: number) => {
      if (active.current !== run || run.finished) return
      playback.report(Math.floor(Math.min(run.draft.durationMs, Math.max(0, now - startedAt))), true)
      frame = requestAnimationFrame(tick)
    }
    frame = requestAnimationFrame(tick)
    return () => cancelAnimationFrame(frame)
  }, [phase, playback])

  useEffect(() => {
    return () => {
      if (active.current) stopRun(active.current)
      active.current = null
    }
  }, [])

  function play(): boolean {
    if (disabled || isBusy(current.current.phase)) return false
    const preparedDraft = onPreparePlay ? onPreparePlay() : draft
    if (!preparedDraft) return false
    if (active.current) stopRun(active.current)
    const token = `run-${++nextPreviewToken}`
    const name = `scene-studio-${token}`
    const run: PreviewRun = {
      draft: preparedDraft,
      token,
      archiveName: `${name}.xsa`,
      abort: new AbortController(),
      finished: false,
      installed: false,
      playing: false,
      awaitingPrepareCommit: onPreparePlay !== undefined,
    }
    active.current = run
    updateStatus({ phase: 'building', archiveName: undefined, runError: undefined, scrubError: undefined })
    playback.report(null, false)
    void build(run, name)
    return true
  }

  async function build(run: PreviewRun, name: string) {
    run.timer = setTimeout(() => fail(run, 'MOD のビルドがタイムアウトしました。'), startTimeoutMs)
    try {
      const result = await buildJavaScriptMod({
        name,
        source: previewMod(run.draft, run.token),
        signal: run.abort.signal,
      })
      if (active.current !== run) return
      clearTimeout(run.timer)
      run.timer = setTimeout(() => fail(run, 'MOD の実行開始を確認できませんでした。'), startTimeoutMs)
      run.archiveAssigned = true
      setArchive({ name: run.archiveName, bytes: result.archive })
      updateStatus({ phase: 'loading' })
    } catch (cause) {
      fail(run, cause)
    }
  }

  function stop(): boolean {
    if (!isBusy(current.current.phase)) return false
    reset()
    return true
  }

  function statusFor(value: PreviewState): ScenePreviewStatus {
    const { phase, archiveName, runError, startupError, scrubError } = value
    const hostError =
      phase === 'idle'
        ? startupError || (simulator.operation.status === 'error' ? simulator.operation.error.message : undefined)
        : undefined
    const error =
      runError ||
      hostError ||
      (scrubError ? `${t('目盛りを動かしてもう一度試してください。')} (${scrubError})` : undefined)
    const canStop = isBusy(phase)
    return { phase: error ? 'error' : phase, archiveName, error, canPlay: !disabled && !canStop, canStop }
  }

  useImperativeHandle(controllerRef, () => ({ play, stop, invalidate, getStatus: () => statusFor(current.current) }))

  const status = statusFor(state)
  const hasError = status.phase === 'error'
  const messages: Record<PreviewPhase, string> = {
    idle: '目盛りを動かすとプレビューが更新されます。再生は先頭から始まります。',
    building: 'MOD をビルド中…',
    loading: 'MOD を読み込み中…',
    playing: 'シーンを再生中',
    finished: 'シーンの再生が完了しました。',
    error: 'プレビューに失敗しました。',
  }

  return (
    <div
      className="scene-studio-wasm"
      data-scene-preview=""
      data-preview-status={status.phase}
      data-preview-archive={status.archiveName}
    >
      <SimulatorViewport
        viewportRef={simulator.viewportRef}
        screenRef={simulator.screenRef}
        className="min-h-[clamp(12rem,32dvh,20rem)] rounded-none border-x-0 shadow-none"
      />
      <div className="scene-studio-wasm-transport flex flex-wrap items-center gap-2 p-3">
        <Button type="button" onClick={play} disabled={!status.canPlay}>
          <Play data-icon="inline-start" />
          {t('ビルドして再生')}
        </Button>
        <Button type="button" variant="outline" disabled={!status.canStop} onClick={stop}>
          <Square data-icon="inline-start" />
          {t('停止')}
        </Button>
        <p
          className={`min-w-0 break-words text-sm ${hasError ? 'text-destructive' : 'text-muted-foreground'}`}
          role={hasError ? 'alert' : 'status'}
        >
          {hasError
            ? `${t(messages.error)} ${t(status.error ?? '')}`
            : t(phase === 'idle' && resettingSimulator ? 'シミュレーターを再起動中…' : messages[phase])}
        </p>
      </div>
    </div>
  )
})
