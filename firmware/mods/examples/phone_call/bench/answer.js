const windowMs = 120000
const ringDelayMs = 1500

export function createBenchAnswer(ticks, timer) {
  const remaining = windowMs - (ticks() >>> 0)
  let armed = remaining > 0
  let expiry
  if (armed)
    expiry = timer.set(() => {
      expiry = undefined
      armed = false
    }, remaining)

  function close() {
    armed = false
    if (expiry !== undefined) timer.clear(expiry)
    expiry = undefined
  }

  return {
    schedule(answer) {
      if (!armed) return
      close()
      const started = ticks() >>> 0
      if (started + ringDelayMs >= windowMs) return
      let active = true
      const handle = timer.set(() => {
        const now = ticks() >>> 0
        if (!active) return
        active = false
        if (now >= started && now < windowMs) answer()
      }, ringDelayMs)
      return () => {
        if (active) timer.clear(handle)
        active = false
      }
    },
    close,
  }
}
