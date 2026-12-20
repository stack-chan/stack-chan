import { Play, Square } from 'lucide-react'
import { memo, useEffect, useLayoutEffect, useRef, useState } from 'react'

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
}: {
  draft: Draft
  cursor: { frame: ScenePreviewFrame; positionMs: number }
  playback: ScenePlayback
  onPreparePlay?: () => Draft | null
  disabled: boolean
}) {
  const { t } = useI18n()
  const active = useRef<PreviewRun | null>(null)
  const lastInteraction = useRef({ draft, cursor })
  const [archive, setArchive] = useState<Archive>()
  const [loadedArchive, setLoadedArchive] = useState<string>()
  const [resettingSimulator, setResettingSimulator] = useState(false)
  const [phase, setPhase] = useState<PreviewPhase>('idle')
  const [error, setError] = useState('')
  const [startupError, setStartupError] = useState('')
  const [scrubError, setScrubError] = useState('')
  const busy = phase === 'building' || phase === 'loading' || phase === 'playing'

  const reset = (keepArchive = false) => {
    const run = active.current
    if (run) stopRun(run)
    active.current = null
    if (!keepArchive) {
      if (archive || run?.archiveAssigned) setResettingSimulator(true)
      setArchive(undefined)
    }
    setLoadedArchive(undefined)
    setPhase('idle')
    setError('')
    playback.report(null, false)
  }

  const fail = (run: PreviewRun, cause: unknown) => {
    if (active.current !== run) return
    reset()
    setError(cause instanceof Error ? cause.message : String(cause))
    setPhase('error')
  }

  const updatePlayback = (run: PreviewRun) => {
    if (!run.installed || run.startedAt === undefined) return
    if (run.finished) {
      clearTimeout(run.timer)
      setPhase('finished')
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
    setPhase('playing')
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
      setStartupError('')
    },
    onTrace: (message) => {
      if (!busy) {
        const scrubFailure = message.match(/\[scene-studio\] scrub failed:\s*([a-z0-9-]+)/i)
        if (scrubFailure) setScrubError(scrubFailure[1])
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
        setStartupError(cause instanceof Error ? cause.message : String(cause))
      }
    },
  })

  useLayoutEffect(() => {
    const previous = lastInteraction.current
    lastInteraction.current = { draft, cursor }
    if (previous.cursor.positionMs !== cursor.positionMs || previous.cursor.frame !== cursor.frame) {
      setScrubError('')
    }
    const run = active.current
    // The play button may apply pending edits before starting. Accept that one commit
    // even when it only normalizes a time field and leaves the draft unchanged.
    if (run?.awaitingPrepareCommit && run.draft === draft) {
      run.awaitingPrepareCommit = false
      return
    }
    if (previous.draft !== draft && (run || phase === 'error')) {
      reset(run?.finished && run.installed)
    } else if (previous.cursor !== cursor && run) {
      if (run.finished && run.installed) {
        setPhase('idle')
        playback.report(null, false)
      } else {
        reset()
      }
    }
  }, [cursor, draft, phase])

  useLayoutEffect(() => {
    const run = active.current
    if (!run || archive?.name !== run.archiveName) return
    const { result, installedMod } = simulator.modState
    if (result.status === 'error' && installedMod?.name === run.archiveName) {
      fail(run, result.error ?? 'MOD archive installation failed')
    } else if (result.status === 'installed' && result.name === run.archiveName && !run.installed) {
      run.installed = true
      setLoadedArchive(result.name)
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

  async function play() {
    const preparedDraft = onPreparePlay ? onPreparePlay() : draft
    if (!preparedDraft) return
    if (active.current) stopRun(active.current)
    setLoadedArchive(undefined)
    setError('')
    setScrubError('')
    playback.report(null, false)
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
    setPhase('building')
    run.timer = setTimeout(() => fail(run, 'MOD のビルドがタイムアウトしました。'), startTimeoutMs)
    try {
      const result = await buildJavaScriptMod({
        name,
        source: previewMod(run.draft, token),
        signal: run.abort.signal,
      })
      if (active.current !== run) return
      clearTimeout(run.timer)
      run.timer = setTimeout(() => fail(run, 'MOD の実行開始を確認できませんでした。'), startTimeoutMs)
      run.archiveAssigned = true
      setArchive({ name: run.archiveName, bytes: result.archive })
      setPhase('loading')
    } catch (cause) {
      fail(run, cause)
    }
  }

  const hostError =
    phase === 'idle'
      ? startupError || (simulator.operation.status === 'error' ? simulator.operation.error.message : '')
      : ''
  const hasError = phase === 'error' || Boolean(hostError || scrubError)
  const errorDetail =
    error || hostError || (scrubError ? `${t('目盛りを動かしてもう一度試してください。')} (${scrubError})` : '')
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
      data-preview-status={hasError ? 'error' : phase}
      data-preview-archive={loadedArchive}
    >
      <SimulatorViewport
        viewportRef={simulator.viewportRef}
        screenRef={simulator.screenRef}
        className="min-h-[clamp(12rem,32dvh,20rem)] rounded-none border-x-0 shadow-none"
      />
      <div className="scene-studio-wasm-transport flex flex-wrap items-center gap-2 p-3">
        <Button type="button" onClick={() => void play()} disabled={disabled || busy}>
          <Play data-icon="inline-start" />
          {t('ビルドして再生')}
        </Button>
        <Button type="button" variant="outline" disabled={!busy} onClick={() => reset()}>
          <Square data-icon="inline-start" />
          {t('停止')}
        </Button>
        <p
          className={`min-w-0 break-words text-sm ${hasError ? 'text-destructive' : 'text-muted-foreground'}`}
          role={hasError ? 'alert' : 'status'}
        >
          {hasError
            ? `${t(messages.error)} ${t(errorDetail)}`
            : t(phase === 'idle' && resettingSimulator ? 'シミュレーターを再起動中…' : messages[phase])}
        </p>
      </div>
    </div>
  )
})
