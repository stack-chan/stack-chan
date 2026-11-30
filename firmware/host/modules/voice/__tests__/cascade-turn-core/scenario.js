import { CascadedConversation, ConversationPipeline, PushToTalk } from 'stackchan/voice'
import { createPcmSink, createPcmSource, mono, pcmMedia } from 'stackchan/voice/media'
import { deferred } from 'stackchan/voice/scope'

export async function exerciseConversation() {
  const tap = PushToTalk.create()
  const capture = createPcmSource(mono(16000), 2560)
  const sink = createPcmSink(mono(24000), () => {})
  let epoch = 0,
    drains = 0,
    releases = 0,
    endTurn = deferred(),
    hold,
    receipt
  const spoken = []
  const output = {
    ...sink,
    budget: { maxBufferedMs: 100, maxBufferedBytes: 4800 },
    begin(_, generation) {
      if (generation !== epoch) throw new Error('speaker epoch')
      return sink
    },
    async finish(outputId) {
      if (hold) {
        receipt.resolve()
        await hold.promise
      }
      drains++
      return { outputId, generation: epoch, state: 'played' }
    },
    async fence(next) {
      epoch = next
      return []
    },
  }
  const runtime = {
    async acquire() {
      return {
        output,
        input: capture.output,
        media: pcmMedia,
        async setInputEnabled() {},
        async close() {
          releases++
        },
      }
    },
  }
  const opened = deferred()
  const conversation = CascadedConversation.create({
    voice: '',
    turnDetector: tap.detector,
    stt: {
      async open(options) {
        opened.resolve()
        return {
          input: createPcmSink(mono(16000), () => {}),
          async close() {},
          async finish() {
            options.onTranscript({ utteranceId: options.utteranceId, text: 'mic', final: true })
          },
        }
      },
    },
    agent: {
      async run({ input }) {
        const text = input[input.length - 1].content[0].text
        const reply = {
          type: 'message',
          role: 'assistant',
          phase: 'final_answer',
          id: 'answer',
          content: [{ type: 'output_text', text }],
        }
        return { status: 'completed', response: { output: text === 'silent' ? [] : [reply] }, appended: [] }
      },
    },
    tts: {
      async open({ format }) {
        const pcm = createPcmSource(format)
        return {
          output: pcm.output,
          async write(text) {
            spoken.push(text)
          },
          async endInput() {
            pcm.end()
          },
          async close() {
            pcm.end()
          },
        }
      },
    },
  })
  const pipeline = ConversationPipeline.create({
    microphone: { runtime },
    speaker: { runtime },
    conversation,
    onEvent(event) {
      if (event.type === 'turn.ended') endTurn.resolve(event.status)
      if (event.type === 'error' && event.fatal) endTurn.reject(new Error(event.code))
    },
  })
  function submit(text) {
    return pipeline.submit({ type: 'message', role: 'user', content: [{ type: 'input_text', text }] })
  }
  await pipeline.start()
  tap.press()
  await opened.promise
  tap.release()
  if ((await endTurn.promise) !== 'completed') throw new Error('microphone turn')
  hold = deferred()
  receipt = deferred()
  const pending = await submit('late')
  await receipt.promise
  const interrupted = pipeline.interrupt()
  hold.resolve()
  await interrupted
  hold = undefined
  if ((await pending.done).status !== 'interrupted') throw new Error('late played receipt')
  if ((await (await submit('again')).done).status !== 'completed') throw new Error('next turn')
  if ((await (await submit('silent')).done).status !== 'completed') throw new Error('silent turn')
  await pipeline.close()
  if (releases !== 1 || drains !== 3 || spoken.join(',') !== 'mic,late,again') throw new Error('playback ownership')
}
