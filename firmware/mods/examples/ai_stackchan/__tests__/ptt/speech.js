export const state = { writes: [], finishes: 0, flushes: 0, closes: 0, creates: 0 }
class Synthesis {
  output = {}
  async write(text) {
    state.writes.push(text)
  }
  async endInput() {
    state.finishes++
    await state.onFinish?.()
  }
  async flush() {
    state.flushes++
    await state.onFlush?.()
  }
  async close() {
    state.closes++
    await state.onClose?.()
  }
}
const createOpenAISpeechTTS = () => {
  state.creates++
  return {
    capabilities: { input: 'segmented', output: 'streaming' },
    async open() {
      return new Synthesis()
    },
  }
}
const createWhisperSTT = () => ({})

export const OpenAISpeechTTS = { create: createOpenAISpeechTTS }
export const WhisperSTT = { create: createWhisperSTT }
