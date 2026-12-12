import { Play, Square } from 'lucide-react'
import { useEffect, useLayoutEffect, useRef, useState } from 'react'

import { useI18n } from '@/app/i18n-provider'
import { SimulatorViewport } from '@/components/stackchan/simulator-surface'
import { Button } from '@/components/ui/button'
import { useSimulatorEngine } from '@/features/simulator/use-simulator-engine'
import { buildJavaScriptMod } from '@/services/mod-builder/mod-build-service'

import { previewMod, type Draft } from './model'

type Archive = { name: string; bytes: Uint8Array }
type PreviewPhase = 'idle' | 'building' | 'loading' | 'playing' | 'finished' | 'error'

type PreviewRun = {
  draft: Draft
  token: string
  archiveName: string
  abort: AbortController
  timer?: ReturnType<typeof setTimeout>
  startedAt?: number
  bootingArchive?: boolean
  finished: boolean
  installed: boolean
  playing: boolean
}

const startTimeoutMs = 30_000
const finishGraceMs = 10_000
let nextPreviewToken = 0

function stopRun(run: PreviewRun) {
  clearTimeout(run.timer)
  run.abort.abort()
}

export function ScenePreview({
  draft,
  onPosition,
  onPlaying,
  disabled,
}: {
  draft: Draft
  onPosition: (ms: number) => void
  onPlaying: (active: boolean) => void
  disabled: boolean
}) {
  const { t } = useI18n()
  const active = useRef<PreviewRun | null>(null)
  const [archive, setArchive] = useState<Archive>()
  const [loadedArchive, setLoadedArchive] = useState<string>()
  const [resettingSimulator, setResettingSimulator] = useState(false)
  const [phase, setPhase] = useState<PreviewPhase>('idle')
  const [error, setError] = useState('')

  const reset = () => {
    if (active.current) {
      if (active.current.bootingArchive) setResettingSimulator(true)
      stopRun(active.current)
    }
    active.current = null
    setArchive(undefined)
    setLoadedArchive(undefined)
    setPhase('idle')
    setError('')
    onPosition(0)
    onPlaying(false)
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
      onPosition(run.draft.durationMs)
      onPlaying(false)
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
    onPlaying(true)
  }

  const simulator = useSimulatorEngine({
    persistence: 'session',
    initialMod: archive,
    clearModFrame: true,
    onReady: () => setResettingSimulator(false),
    onTrace: (message) => {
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
      else if (!archive) setResettingSimulator(false)
    },
  })

  useLayoutEffect(() => {
    const run = active.current
    if (run && run.draft !== draft) reset()
  }, [draft])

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
      onPosition(Math.floor(Math.min(run.draft.durationMs, Math.max(0, now - startedAt))))
      frame = requestAnimationFrame(tick)
    }
    frame = requestAnimationFrame(tick)
    return () => cancelAnimationFrame(frame)
  }, [phase, onPosition])

  useEffect(() => {
    return () => {
      if (active.current) stopRun(active.current)
      active.current = null
    }
  }, [])

  async function play() {
    reset()
    const token = `run-${++nextPreviewToken}`
    const name = `scene-studio-${token}`
    const run: PreviewRun = {
      draft,
      token,
      archiveName: `${name}.xsa`,
      abort: new AbortController(),
      finished: false,
      installed: false,
      playing: false,
    }
    active.current = run
    setPhase('building')
    run.timer = setTimeout(() => fail(run, 'MOD のビルドがタイムアウトしました。'), startTimeoutMs)
    try {
      const result = await buildJavaScriptMod({
        name,
        source: previewMod(draft, token),
        signal: run.abort.signal,
      })
      if (active.current !== run) return
      clearTimeout(run.timer)
      run.timer = setTimeout(() => fail(run, 'MOD の実行開始を確認できませんでした。'), startTimeoutMs)
      run.bootingArchive = true
      setArchive({ name: run.archiveName, bytes: result.archive })
      setPhase('loading')
    } catch (cause) {
      fail(run, cause)
    }
  }

  const busy = phase === 'building' || phase === 'loading' || phase === 'playing'
  const hostError = phase === 'idle' && simulator.operation.status === 'error' ? simulator.operation.error.message : ''
  const hasError = phase === 'error' || Boolean(hostError)
  const messages: Record<PreviewPhase, string> = {
    idle: '先頭から再生します。スクラブではタイムライン上の位置だけが変わります。',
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
        <Button type="button" variant="outline" disabled={!busy} onClick={reset}>
          <Square data-icon="inline-start" />
          {t('停止')}
        </Button>
        <p
          className={`min-w-0 break-words text-sm ${hasError ? 'text-destructive' : 'text-muted-foreground'}`}
          role={hasError ? 'alert' : 'status'}
        >
          {hasError
            ? `${t(messages.error)} ${t(error || hostError)}`
            : t(phase === 'idle' && resettingSimulator ? 'シミュレーターを再起動中…' : messages[phase])}
        </p>
      </div>
    </div>
  )
}
