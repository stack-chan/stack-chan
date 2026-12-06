import { defineMod } from 'mod-kit'
import type { ButtonInputEvent } from 'input-event'
import type { StackchanContext } from 'capabilities'
import type { Agent, STT, TTS } from 'stackchan/voice/contracts'

let nextReply = 0
let toneFixture: Uint8Array | undefined

function getToneFixture(sampleRate: number): Uint8Array {
  if (toneFixture) return toneFixture
  const frames = 4800
  const pcm = new Uint8Array(frames * 2)
  const view = new DataView(pcm.buffer)
  for (let i = 0; i < frames; i++) {
    const envelope = Math.min(1, i / 160, (frames - i) / 480)
    const value = Math.round(Math.sin((2 * Math.PI * 660 * i) / sampleRate) * 5000 * envelope)
    view.setInt16(i * 2, value, true)
  }
  toneFixture = pcm
  return pcm
}

// Deterministic local fixture: microphone PCM is consumed locally and never sent
// to a provider. One final transcript is emitted when the PTT turn ends.
function makeLocalStt(pcm: StackchanContext['audio']['pcm']): STT { return {
  async open({ format: inputFormat, onTranscript, utteranceId }) {
    let inputBytes = 0
    let closed = false
    let finished = false
    return {
      input: pcm.createSink(inputFormat, (bytes) => {
        inputBytes += bytes.byteLength
      }),
      async finish() {
        if (closed || finished) return
        finished = true
        onTranscript({ utteranceId, text: `local fixture input (${inputBytes} bytes)`, final: true })
      },
      async close() {
        closed = true
      },
    }
  },
}

}

const localAgent: Agent = {
  async run({ sessionId, turnId }) {
    const text = `Local Conversation fixture reply ${++nextReply}.`
    return {
      status: 'completed',
      response: {
        id: `${sessionId}-${turnId}`,
        status: 'completed',
        output: [{ type: 'message', id: `${turnId}-reply`, role: 'assistant', content: [{ type: 'output_text', text }] }],
      },
      appended: [],
    }
  },
}

// No speech synthesis or network is used. This emits a short local tone for
// every accepted TTS text chunk, so the real Conversation audio path is visible.
function makeLocalToneTts(pcm: StackchanContext['audio']['pcm']): TTS { return {
  capabilities: { input: 'segmented', output: 'streaming' },
  async open({ format: outputFormat }) {
    const source = pcm.createSource(outputFormat)
    const frames = getToneFixture(outputFormat.sampleRate)
    let pending = Promise.resolve()
    let ended = false
    return {
      output: source.output,
      write(text) {
        if (ended) return Promise.reject(new Error('tone source ended'))
        if (!text) return Promise.resolve()
        pending = pending.then(() => source.push(frames))
        return pending
      },
      flush() {
        return pending
      },
      async endInput() {
        await pending
        if (ended) return
        ended = true
        source.end()
      },
      async close() {
        if (ended) return
        ended = true
        source.end()
      },
    }
  },
}

}

export const { onContextCreated, onClose } = defineMod({
  async setup(context, _options, scope) {
    // This identifies MOD entrypoint setup, not proof that this host has audio hardware.
    trace('[api-study] 03-conversation ready\n')
    const button = context.input.button?.a
    if (!button) {
      context.ui.showBalloon('Button A is required.')
      return
    }
    const turn = context.conversation.PushToTalk.create()
    if (!turn.ok) {
      context.ui.showBalloon(turn.error.message)
      return
    }
    const ptt = turn.value
    let closed = false
    const prepared = context.conversation.CascadedConversation.create({
      provider: {
        stt: makeLocalStt(context.audio.pcm),
        agent: localAgent,
        tts: makeLocalToneTts(context.audio.pcm),
        turnDetector: ptt.detector,
        voice: 'local-tone-fixture',
      },
      microphoneMuted: false,
      onEvent(event) {
        if (closed) return
        if (event.type === 'input.transcript') context.ui.showBalloon(`Local STT fixture: ${event.value.text}`)
        else if (event.type === 'output.text') context.ui.showBalloon(event.delta)
        else if (event.type === 'turn.ended') context.ui.showBalloon(`Local turn ${event.status}; press/release A to retry.`)
        else if (event.type === 'error') context.ui.showBalloon(`Conversation fixture: ${event.code}`)
      },
    })
    if (!prepared.ok) {
      context.ui.showBalloon(prepared.error.message)
      return
    }
    const opened = await prepared.value.start()
    if (!opened.ok) {
      context.ui.showBalloon(opened.error.message)
      return
    }
    const session = opened.value
    const previousHandler = button.onEvent
    const handler = (event: ButtonInputEvent) => {
      if (closed) return
      if (event.kind !== 'button') return
      if (event.pressed) ptt.press()
      else ptt.release()
    }
    button.onEvent = handler
    scope.own(async () => {
      closed = true
      if (button.onEvent === handler) button.onEvent = previousHandler
      const stopped = await session.close({ mode: 'abort' })
      if (!stopped.ok) trace(stopped.error.message + '\n')
      context.ui.hideBalloon()
    })
    context.ui.showBalloon('Local Conversation fixture. Hold A, then release. Mic, agent and tone are local; no service calls.')
    trace('[03-conversation] deterministic local Conversation fixture ready; no network providers\n')
  },
})
