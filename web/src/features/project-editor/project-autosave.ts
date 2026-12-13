export function createProjectAutosave<T>(
  save: (state: T) => Promise<void>,
  onError: (error: unknown) => void,
  shouldPause: (error: unknown) => boolean = () => false
) {
  let latest: { state: T } | undefined
  let running: Promise<void> | undefined
  let timer: ReturnType<typeof setTimeout> | undefined
  let paused = false

  const flush = (): Promise<void> => {
    clearTimeout(timer)
    timer = undefined
    if (running) return running
    if (paused) return Promise.resolve()
    let failed: typeof latest
    running = (async () => {
      while (latest) {
        const saving = latest
        try {
          await save(saving.state)
        } catch (error) {
          onError(error)
          if (shouldPause(error)) {
            paused = true
            return
          }
          if (latest !== saving) continue
          failed = saving
          return
        }
        if (latest === saving) latest = undefined
      }
    })().finally(() => {
      running = undefined
      if (latest && latest !== failed) schedule()
    })
    return running
  }

  const schedule = () => {
    if (!paused && !running && timer === undefined)
      timer = setTimeout(() => {
        void flush()
      }, 200)
  }

  return {
    submit(state: T) {
      latest = { state }
      // 入力イベントから保存の直列化処理を分離し、待機中の編集は最後の状態にまとめる
      schedule()
    },
    flush,
    discardPending() {
      clearTimeout(timer)
      timer = undefined
      latest = undefined
      paused = false
    },
    get pending() {
      return latest !== undefined
    },
  }
}
