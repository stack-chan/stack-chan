export function createModeController(open, showError, syncChoice) {
  let current = 'off'
  let stop
  let pending = Promise.resolve()
  let revision = 0
  let closed = false

  function select(mode) {
    const requested = ++revision
    pending = pending
      .catch(() => {})
      .then(async () => {
        if (requested !== revision || (current === mode && !(mode === 'off' && stop))) return
        try {
          try {
            await stop?.()
            stop = undefined
          } finally {
            current = 'off'
          }
          if (requested !== revision || mode === 'off') return
          const cleanup = open(mode)
          if (typeof cleanup === 'function') {
            stop = cleanup
            current = mode
          }
        } finally {
          if (!closed && requested === revision && current !== mode) syncChoice?.(current)
        }
      })
    return pending
  }

  return {
    select(mode) {
      if (closed) return
      return select(mode).catch(showError)
    },
    close() {
      if (!closed) {
        closed = true
        select('off')
      }
      return pending
    },
  }
}
