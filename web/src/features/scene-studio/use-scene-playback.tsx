import { useState, useSyncExternalStore } from 'react'
import { useI18n } from '@/app/i18n-provider'

type PlaybackSnapshot = Readonly<{ positionMs: number | null; playing: boolean }>
const idle: PlaybackSnapshot = { positionMs: null, playing: false }

export function createScenePlayback() {
  let snapshot = idle
  const listeners = new Set<() => void>()
  return {
    getSnapshot: () => snapshot,
    subscribe(listener: () => void) {
      listeners.add(listener)
      return () => {
        listeners.delete(listener)
      }
    },
    report(positionMs: number | null, playing: boolean) {
      if (snapshot.positionMs === positionMs && snapshot.playing === playing) return
      snapshot = { positionMs, playing }
      listeners.forEach((listener) => listener())
    },
  }
}

export type ScenePlayback = ReturnType<typeof createScenePlayback>

export function useScenePlayback(): ScenePlayback {
  // Keep the clock outside the document render tree. Only the transport and
  // timeline leaves read it, so an animation frame never updates editor state.
  const [playback] = useState(createScenePlayback)
  return playback
}

export function ScenePlaybackPosition({
  playback,
  cursor,
  durationMs,
}: {
  playback: ScenePlayback
  cursor: number
  durationMs: number
}) {
  const { t } = useI18n()
  const { positionMs, playing } = useSyncExternalStore(playback.subscribe, playback.getSnapshot)
  const currentPosition = Math.min(positionMs ?? cursor, durationMs)
  return (
    <span data-playing={playing} data-position-ms={currentPosition}>
      {t(positionMs === null ? 'プレビュー位置' : 'WASM 再生位置')} <b>{(currentPosition / 1000).toFixed(3)} s</b>
    </span>
  )
}
