import Modules from 'modules'
import { createDecisionsReactions } from 'openai-live-decisions-reactions'
import { LiveSession } from 'openai-live-session'
import * as Voice from 'stackchan/voice'
import { wait } from 'stackchan-util'

const SESSION = 'openai-live:session'
const MUTE = 'openai-live:mute'
const WAKE = 'openai-live:wake'
let session, stopWake
const messages = {
  idle: 'OpenAI 会話を終了しました',
  connecting: 'OpenAI に接続中',
  connected: 'OpenAI 会話中',
  closing: '会話を終了中',
  configuration: 'API キーを設定してください',
  error: '会話エラー。もう一度開始してください',
}

export function onContextCreated(robot) {
  const { microphone, speaker } = robot.audio
  if (!Voice.getLiveConversation) {
    robot.ui.showBalloon('OpenAI WebRTC: ホストとMODをセットで更新してください')
    return
  }
  const liveProvider = Voice.getLiveConversation(microphone, speaker)
  if (!liveProvider) {
    robot.ui.showBalloon('OpenAI WebRTC 対応ホストが必要です')
    return
  }
  const drawer = robot.ui.drawer
  const settings = (Modules.has('mod/config') ? Modules.importNow('mod/config').openaiLive : undefined) ?? {}
  const networkReady = robot.connectivity.network?.ready
  let coordinator
  let wakeUnavailable = false
  let manualPending = false
  let disposed = false
  function renderWake() {
    if (disposed || !coordinator) return
    if (coordinator.status === 'fault') {
      robot.ui.showBalloon('音声の解放を確認できません')
    } else if (wakeUnavailable) {
      robot.ui.showBalloon('ウェイクワードを開始できません')
    } else if (coordinator.wakeEnabled && coordinator.status === 'listening') {
      robot.ui.showBalloon('「Hi, Stack Chan」で会話を開始')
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
  session = new LiveSession({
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
        drawer.setDrawerButtonState(SESSION, active)
        drawer.setDrawerButtonState(MUTE, false)
        robot.ui.showBalloon(coordinator && state === 'connected' ? '話しかけてください' : messages[state])
      } catch {
        // Display failures must not prevent native audio/radio cleanup.
      }
      // Never log credentials, server error bodies, SDP or transcripts.
      trace(`[openai-live] ${state}\n`)
    },
  })
  stopWake = undefined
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
            if (opening.status === 'unavailable' && scope.isCurrent()) wakeUnavailable = true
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
        stopWake = () => {
          disposed = true
          return coordinator.shutdown()
        }
        drawer.addDrawerButton({
          key: WAKE,
          label: 'ウェイクワード待機',
          kind: 'toggle',
          initialState: false,
          callback: () => {
            wakeUnavailable = false
            afterWake(coordinator.wakeEnabled ? coordinator.disable() : coordinator.enable())
          },
        })
      }
    } catch {
      // An optional firmware capability cannot replace the established manual path.
      coordinator = undefined
      stopWake = undefined
    }
  }
  drawer.addDrawerButton({
    key: SESSION,
    label: 'OpenAI 会話',
    kind: 'toggle',
    initialState: false,
    callback: () => {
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
  drawer.addDrawerButton({
    key: MUTE,
    label: 'マイクミュート',
    kind: 'toggle',
    initialState: false,
    callback: () => {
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
        drawer.setDrawerButtonState(MUTE, value)
      })
    },
  })
}

export function onClose() {
  return stopWake ? stopWake() : session?.stop()
}
