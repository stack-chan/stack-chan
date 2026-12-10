import { createDecisionsReactions } from 'ptbr-voice-decisions-reactions'
import { LiveSession } from 'ptbr-voice-session'
import * as Voice from 'stackchan/voice'
import { wait } from 'stackchan-util'

const SESSION = 'openai-live:session'
const MUTE = 'openai-live:mute'
const WAKE = 'openai-live:wake'
const messages = {
  idle: 'Conversa OpenAI encerrada',
  connecting: 'Conectando à OpenAI',
  connected: 'Conversa OpenAI ativa',
  closing: 'Encerrando conversa',
  configuration: 'Configure a chave da API',
  error: 'Erro na conversa. Inicie novamente',
}

export function openLiveMode(robot, settings) {
  const { microphone, speaker } = robot.audio
  if (!Voice.getLiveConversation) {
    robot.ui.showBalloon('OpenAI WebRTC: atualize o host e o MOD juntos')
    return
  }
  const liveProvider = Voice.getLiveConversation(microphone, speaker)
  if (!liveProvider) {
    robot.ui.showBalloon('Este host precisa de suporte a OpenAI WebRTC')
    return
  }
  const drawer = robot.ui.drawer
  const controls = []
  const addControl = (spec) => controls.push(drawer.addDrawerButton(spec))
  const networkReady = robot.connectivity.network?.ready
  let coordinator
  let wakeUnavailable = false
  let manualPending = false
  let disposed = false
  let statusBalloon
  function showStatus(text) {
    statusBalloon = robot.ui.showBalloon(text)
  }
  function renderWake() {
    if (disposed || !coordinator) return
    if (coordinator.status === 'fault') {
      showStatus('Não foi possível confirmar a liberação do áudio')
    } else if (wakeUnavailable) {
      showStatus('Não foi possível iniciar a palavra de ativação')
    } else if (coordinator.wakeEnabled && coordinator.status === 'listening') {
      showStatus('Diga "Hi, Stack Chan" para conversar')
    }
    drawer.setDrawerButtonState(WAKE, coordinator.wakeEnabled)
  }
  function afterWake(task) {
    // Render opt-in immediately; a listening balloon still requires acquired audio.
    if (!disposed && coordinator) {
      try {
        drawer.setDrawerButtonState(WAKE, coordinator.wakeEnabled)
      } catch {}
    }
    // A rendering error must not stop serialized audio handoff and teardown.
    void Promise.resolve(task)
      .then(renderWake)
      .catch(() => {})
  }
  function stopListening() {
    afterWake(coordinator.disable())
  }
  let changingMute = false
  let liveConnected = false
  let lastMouthUpdate = -Infinity
  let lastMouth = 0
  let releaseFacePause
  function updateMouth(value) {
    if (value === lastMouth) return
    lastMouth = value
    try {
      robot.face.setMouthOpen(value, true)
    } catch {
      // A rendering failure must not prevent session cleanup.
    }
  }
  const session = new LiveSession({
    createConversation: liveProvider.create,
    createPipeline: (conversation) =>
      Voice.ConversationPipeline.create({
        conversation,
        microphone,
        speaker,
        onEvent(event) {
          if (event.type !== 'output.level' || !liveConnected) return
          const now = Date.now()
          if (event.value !== 0 && now - lastMouthUpdate < 100) return
          lastMouthUpdate = event.value === 0 ? -Infinity : now
          updateMouth(Math.min(10, Math.round((event.value * 32768) / 200)) / 10)
        },
        mediaBudget: { maxBufferedBytes: 128 * 1024, maxBufferedMs: 1000 },
      }),
    networkReady,
    openRealtimePerformance: () => robot.conversation.openRealtimePerformance?.(),
    settings,
    reactions: settings.decisionsReactions === true ? createDecisionsReactions(robot, wait) : undefined,
    onState(state) {
      const active = ['connecting', 'connected', 'closing'].includes(state)
      liveConnected = state === 'connected'
      if (!liveConnected) {
        lastMouthUpdate = -Infinity
        updateMouth(0)
      }
      try {
        if (active) releaseFacePause ??= robot.ui.pauseFaceMotion?.()
        else if (releaseFacePause) {
          const resume = releaseFacePause
          releaseFacePause = undefined
          resume()
        }
      } catch {
        // Optional face controls must not prevent session cleanup.
      }
      try {
        if (disposed) return
        drawer.setDrawerButtonState(SESSION, active)
        drawer.setDrawerButtonState(MUTE, false)
        showStatus(coordinator && state === 'connected' ? 'Pode falar' : messages[state])
      } catch {
        // Display failures must not prevent native audio/radio cleanup.
      }
      // Never log credentials, server error bodies, SDP or transcripts.
      trace(`[openai-live] ${state}\n`)
    },
  })
  if (networkReady && typeof settings.apiKey === 'string' && settings.apiKey.trim()) {
    try {
      const wakeWord = Voice.getWakeWordSupport?.(microphone, speaker)
      if (wakeWord) {
        const live = session
        coordinator = wakeWord.createConversation({
          async openDetector(onWake, scope, onFault) {
            const opening = await wakeWord.openDetector(
              () => {
                onWake()
                afterWake(coordinator.whenIdle())
              },
              scope,
              () => {
                wakeUnavailable = true
                onFault()
                afterWake(coordinator.whenIdle())
              },
            )
            if ('status' in opening && opening.status === 'unavailable' && scope.isCurrent()) wakeUnavailable = true
            return opening
          },
          startConversation(onEnded, scope) {
            manualPending = false
            if (!scope.isCurrent()) return { close() {} }
            return live.startOwned((reason) => {
              onEnded(reason)
              afterWake(coordinator.whenIdle())
            })
          },
        })
        addControl({
          key: WAKE,
          label: 'Aguardando palavra de ativação',
          kind: 'toggle',
          initialState: false,
          callback: () => {
            if (disposed) return
            wakeUnavailable = false
            afterWake(coordinator.wakeEnabled ? coordinator.disable() : coordinator.enable())
          },
        })
      }
    } catch {
      // An optional firmware capability cannot replace the established manual path.
      coordinator = undefined
    }
  }
  addControl({
    key: SESSION,
    label: 'Conversa OpenAI',
    kind: 'toggle',
    initialState: false,
    callback: () => {
      if (disposed) return
      if (!coordinator) {
        if (session.active) void session.stop()
        else void session.start()
        return
      }
      wakeUnavailable = false
      if (
        session.active ||
        manualPending ||
        ['starting-conversation', 'conversing', 'closing-conversation'].includes(coordinator.status)
      ) {
        manualPending = false
        afterWake(coordinator.stop())
      } else {
        manualPending = true
        const starting = coordinator.startManually()
        afterWake(
          starting.then(() => {
            manualPending = false
          }),
        )
      }
    },
  })
  addControl({
    key: MUTE,
    label: 'Microfone mudo',
    kind: 'toggle',
    initialState: false,
    callback: () => {
      if (disposed) return
      if (coordinator && !session.active) {
        // Mute must not imply privacy while the local wake detector is listening.
        if (coordinator.wakeEnabled) stopListening()
        drawer.setDrawerButtonState(MUTE, false)
        return
      }
      if (changingMute) return
      changingMute = true
      const muted = !session.active?.muted
      void session.setMicrophoneMuted(muted).then((value) => {
        changingMute = false
        if (!disposed) drawer.setDrawerButtonState(MUTE, value)
      })
    },
  })
  return async () => {
    disposed = true
    statusBalloon?.[Symbol.dispose]()
    for (const control of controls) control?.[Symbol.dispose]()
    if (coordinator) await coordinator.shutdown()
    await session.stop()
    if (session.releaseFailed || coordinator?.status === 'fault') {
      throw new Error('Conversation audio release unconfirmed')
    }
  }
}
