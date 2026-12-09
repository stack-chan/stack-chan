type ReadOptions = {
  controlReadback?: boolean
  initialDelay: number
  elapsed: () => number
  schedule: (callback: () => void, delay: number) => void
  request: (timeout: number, success: (value: Uint8Array) => void, failure: (error: unknown) => void) => void
  retryable: (error: unknown) => boolean
  done: (value: Uint8Array, attempts: number) => void
  fail: (error: unknown) => void
}
const maxAttempts = 4
export const servoReadRecoveryMs = 8
const perAttemptMs = 50

export function guardedServoRead(options: ReadOptions) {
  const budgetMs = options.controlReadback ? 550 : 260
  let attempts = 0
  const timeout = () => new Error('Servo read time budget expired')
  function attempt() {
    const remaining = budgetMs - options.elapsed()
    if (remaining <= 0) {
      options.fail(timeout())
      return
    }
    attempts++
    options.request(
      Math.min(remaining, perAttemptMs),
      (value) => {
        if (options.elapsed() > budgetMs) options.fail(timeout())
        else options.done(value, attempts)
      },
      (error) => {
        if (
          !options.retryable(error) ||
          attempts >= maxAttempts ||
          options.elapsed() + servoReadRecoveryMs >= budgetMs
        ) {
          options.fail(error)
          return
        }
        options.schedule(attempt, servoReadRecoveryMs)
      },
    )
  }
  options.schedule(attempt, options.initialDelay)
}
