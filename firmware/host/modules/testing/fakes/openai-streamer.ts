const calls: Array<Record<string, unknown>> = []

export default class FakeOpenAIStreamer {
  closed = false
  constructor(options: Record<string, unknown> & { onDone?: () => void }) {
    calls.push(options)
    options.onDone?.()
  }
  close() {
    this.closed = true
  }
}

export function getOpenAIStreamerCalls() {
  return calls
}

export function resetOpenAIStreamer() {
  calls.length = 0
}
