import type { Frame, Scene, SceneFactory, ScenePresentation } from 'stackchan/scene'

type ScrubCommand = { frame: ScenePresentation | null; positionMs: number }

const MAX_POSITION_MS = 0x7fffffff

function isPosition(value: number): boolean {
  return Number.isInteger(value) && value >= 0 && value <= MAX_POSITION_MS
}

export function createSceneStudioScrubber(sceneFactory: SceneFactory, reportError: (reason: string) => void) {
  let current: Scene | undefined
  let pending: string | undefined
  let rendering: Promise<void> | undefined
  let closed = false

  const release = async () => {
    const scene = current
    current = undefined
    const result = await scene?.stop()
    if (result?.ok === false) reportError(result.error.code)
  }

  const render = async () => {
    while (!closed && pending !== undefined) {
      await release()
      if (closed) return
      const message = pending
      pending = undefined
      let command: ScrubCommand
      try {
        command = JSON.parse(message)
      } catch {
        reportError('invalid-frame')
        continue
      }
      if (!command || typeof command !== 'object') {
        reportError('invalid-frame')
        continue
      }
      const { frame, positionMs } = command
      if (frame === null) continue
      if (
        !frame ||
        !isPosition(positionMs) ||
        !isPosition(frame.effectStartedMs) ||
        frame.effectStartedMs > positionMs
      ) {
        reportError('invalid-position')
        continue
      }
      const { expression, hands, object, effect, neck } = frame
      const scrubFrame: Frame = { expression, hands, object, effect, neck }
      if (Object.values(scrubFrame).every((value) => value === undefined)) continue
      // A single cue preserves the current effect's age when the Host seeks
      // to the playhead. The normal Scene renderer owns the paused output.
      const scene = sceneFactory.create({
        durationMs: positionMs,
        cues: [{ atMs: frame.effectStartedMs, frame: scrubFrame }],
      })
      if (scene.ok === false) {
        reportError(scene.error.code)
        continue
      }
      current = scene.value
      const result = await current.seekTo(positionMs)
      if (result.ok === false) reportError(result.error.code)
    }
  }

  const flush = () => {
    if (closed || rendering || pending === undefined) return
    rendering = render()
      .catch(() => reportError('output-failed'))
      .finally(() => {
        rendering = undefined
        flush()
      })
  }

  return {
    receive(message: string): void {
      if (closed) return
      pending = message
      flush()
    },
    async close(): Promise<void> {
      closed = true
      pending = undefined
      await rendering
      await release()
    },
  }
}
