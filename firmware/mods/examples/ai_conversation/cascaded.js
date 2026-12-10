import { Emotion, EmotionNames, emotionFromName } from 'face-state'
import * as Piu from 'piu/MC'
import { Agent, adaptRobotCamera, OpenAIResponsesLLM, ToolSet, Vision } from 'stackchan/ai'
import { getLocalTTS } from 'stackchan/voice'
import { OpenAISpeechTTS, WhisperSTT } from 'stackchan/voice/speech'

const { Behavior, Container, Label, Skin, Style } = /** @type {any} */ (Piu)

class TalkButtonBehavior extends Behavior {
  onCreate(_content, onEvent) {
    this.onEvent = onEvent
  }
  onTouchBegan(content, id, x, y, ticks) {
    if (this.touch !== undefined || !content.active) return
    this.touch = id
    content.captureTouch(id, x, y, ticks)
    content.state = 1
    this.onEvent({ pressed: true })
  }
  onTouchEnded(content, id) {
    if (this.touch !== id) return
    this.touch = undefined
    content.state = 0
    this.onEvent({ pressed: false })
  }
  onTouchCancelled(content, id) {
    this.onTouchEnded(content, id)
  }
}

/**
 * @template T
 * @param {import('stackchan-result').Result<T, { code: string }>} result
 */
function unwrap(result) {
  if (result.ok === false) throw new Error(result.error.code)
  return result.value
}

/**
 * @param {Parameters<import('mod-kit').ModSetup>[0]} context
 * @param {Parameters<import('mod-kit').ModSetup>[1]['config']} config
 */
export function openCascadedMode(context, config) {
  const prefs = config.ai
  if (!prefs?.token?.trim()) {
    context.ui.showBalloon('Configure ai.token for Cascaded mode')
    return
  }
  const useLocalTTS = config.tts?.type === 'sanotts'
  const localTTS = useLocalTTS ? getLocalTTS() : undefined
  if (useLocalTTS && !localTTS) {
    context.ui.showBalloon('This host does not support sanoTTS')
    return
  }
  const llm = OpenAIResponsesLLM.create({ apiKey: prefs.token, model: prefs.model ?? 'gpt-4o-mini' })
  /** @type {import('stackchan/ai').Tool[]} */
  const registered = [
    {
      definition: {
        type: 'function',
        name: 'set_emotion',
        description: 'Change the robot facial expression.',
        parameters: {
          type: 'object',
          properties: { emotion: { type: 'string', enum: EmotionNames } },
          required: ['emotion'],
          additionalProperties: false,
        },
      },
      execute({ emotion }) {
        const value = typeof emotion === 'string' ? emotionFromName(emotion) : undefined
        if (value === undefined) throw new Error('invalid emotion')
        context.face.setEmotion(value)
        return { emotion }
      },
    },
  ]
  if (context.camera) {
    const vision = Vision.create({ camera: adaptRobotCamera(context.camera), llm })
    registered.push({
      definition: {
        type: 'function',
        name: 'observe',
        description: 'Look through the robot camera to answer a question.',
        parameters: {
          type: 'object',
          properties: { question: { type: 'string' } },
          required: ['question'],
          additionalProperties: false,
        },
      },
      execute: ({ question }, context) => vision.observe({ question: String(question) }, context),
    })
  }
  const tools = ToolSet.create(registered)
  const agent = Agent.create({
    llm,
    tools,
    maxToolRounds: 4,
    instructions:
      'あなたは手のひらサイズのスタックチャンです。絵文字や読み上げ用でない記号を使わず、短い日本語のひとことで話してください。気持ちはset_emotionで顔に表してください。',
  })
  const talk = unwrap(context.conversation.PushToTalk.create())
  const prepared = unwrap(
    context.conversation.CascadedConversation.create({
      provider: {
        agent,
        stt: WhisperSTT.create({ apiKey: prefs.token, maxAudioBytes: 192000 + 2560 }),
        tts: localTTS?.tts ?? OpenAISpeechTTS.create({ apiKey: prefs.token }),
        turnDetector: talk.detector,
        voice: localTTS ? 'default' : (prefs.voice ?? 'alloy'),
      },
      mediaBudget: { maxBufferedMs: 250, maxBufferedBytes: 24576 },
      onEvent(event) {
        if (disposed || context.lifecycle.closed || failed) return
        if (event.type === 'error') {
          if (event.fatal) {
            failed = true
            inputRevision++
            const pendingOpen = opening
            recovering = pendingOpen
              ?.then(
                (session) => session.close({ mode: 'abort' }),
                () => undefined,
              )
              .then((result) => {
                if (result) unwrap(result)
              })
              .finally(() => {
                if (opening === pendingOpen) opening = undefined
                failed = false
                recovering = undefined
              })
            void recovering?.catch(() => {})
          }
          if (recording) talk.release()
          recording = false
          resetFace()
          context.ui.showBalloon(event.code === 'input_overrun' ? '6秒以内で話してね' : `音声対話: ${event.code}`)
        } else if (event.type === 'input.transcript' && event.value.final && !event.value.text.trim()) {
          resetFace()
        } else if (event.type === 'turn.started') {
          releaseFacePause ??= context.ui.pauseFaceMotion?.()
          void opening?.then(
            (session) => {
              if (!disposed && !context.lifecycle.closed) session.setVolume?.(context.audio.volume)
            },
            () => {},
          )
        } else if (event.type === 'output.level' && releaseFacePause) {
          const now = Date.now()
          if (event.value !== 0 && now - lastMouthUpdate < 100) return
          lastMouthUpdate = event.value === 0 ? -Infinity : now
          context.face.setMouthOpen(Math.min(1, event.value * 160), true)
        } else if (event.type === 'turn.ended') {
          resetFace()
        }
      },
    }),
  )
  const button = context.input.button?.a
  let talkButton, credit, opening, recovering, releaseFacePause
  let disposed = false
  let failed = false
  let recording = false
  let lastMouthUpdate = -Infinity
  let inputRevision = 0

  function resetFace() {
    releaseFacePause?.()
    releaseFacePause = undefined
    lastMouthUpdate = -Infinity
    context.face.setMouthOpen(0, true)
    context.face.setEmotion(Emotion.NEUTRAL)
  }

  async function onButton({ pressed }) {
    if (disposed || context.lifecycle.closed) return
    const revision = ++inputRevision
    if (!pressed) {
      if (recording) {
        recording = false
        releaseFacePause ??= context.ui.pauseFaceMotion?.()
        context.face.setMouthOpen(0, true)
        context.face.setEmotion(Emotion.DOUBTFUL)
        talk.release()
      }
      return
    }
    if (failed) {
      await recovering
      if (disposed || context.lifecycle.closed || failed || revision !== inputRevision) return
    }
    if (recording) return
    opening ??= prepared
      .start()
      .then(unwrap)
      .catch((error) => {
        opening = undefined
        throw error
      })
    const session = await opening
    if (disposed || context.lifecycle.closed || failed || revision !== inputRevision) return
    session.setVolume?.(context.audio.volume)
    recording = true
    context.face.setEmotion(Emotion.HAPPY)
    talk.press()
  }

  const handleButton = (event) => {
    void onButton(event).catch(() => {
      if (!disposed && !context.lifecycle.closed) context.ui.showBalloon('Could not start Cascaded conversation')
    })
  }
  const unsubscribe = button?.subscribe(handleButton)
  if (localTTS?.kind === 'sanotts') {
    const style = new Style({ font: 'k8x12-12', color: 'white', horizontal: 'center' })
    credit = new Container(null, {
      name: 'sano-voice-credit',
      left: 0,
      right: 0,
      bottom: 0,
      height: 32,
      skin: new Skin({ fill: 'black' }),
      contents: [
        new Label(null, {
          left: 0,
          right: 0,
          top: 0,
          height: 16,
          style,
          string: '音声：つくよみちゃんコーパス (C) 夢前黎',
        }),
        new Label(null, {
          left: 0,
          right: 0,
          bottom: 0,
          height: 16,
          style,
          string: 'https://tyc.rei-yumesaki.net/material/corpus/',
        }),
      ],
    })
    context.ui.addEffect(credit)
  }
  if (!button) {
    talkButton = new Container(handleButton, {
      name: 'ai-push-to-talk',
      width: 144,
      height: 40,
      bottom: 32,
      active: true,
      skin: new Skin({ fill: ['#263746', '#166b70'] }),
      Behavior: TalkButtonBehavior,
      contents: [
        new Label(null, {
          left: 0,
          right: 0,
          top: 0,
          bottom: 0,
          style: new Style({ font: 'k8x12-12', color: 'white', horizontal: 'center' }),
          string: '押して話す',
        }),
      ],
    })
    context.ui.addEffect(talkButton)
  }
  return async () => {
    disposed = true
    unsubscribe?.()
    if (talkButton) {
      talkButton.active = false
      context.ui.removeEffect(talkButton)
    }
    if (credit) context.ui.removeEffect(credit)
    const session = await opening?.catch(() => undefined)
    const closing = session?.close({ mode: 'abort' })
    if (recording) {
      recording = false
      talk.release()
    }
    resetFace()
    if (closing) unwrap(await closing)
  }
}
