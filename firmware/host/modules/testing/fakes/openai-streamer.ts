const calls: Array<Record<string, unknown>> = []

export default class FakeOpenAIStreamer {
  static autoComplete = true
  closed = false
  constructor(options: Record<string, unknown> & { onDone?: () => void }) {
    calls.push(options)
    if (FakeOpenAIStreamer.autoComplete) options.onDone?.()
  }
  close() {
    this.closed = true
  }
}

export function getOpenAIStreamerCalls() {
  return calls
}

export function resetOpenAIStreamer() {
  FakeOpenAIStreamer.autoComplete = true
  calls.length = 0
}
