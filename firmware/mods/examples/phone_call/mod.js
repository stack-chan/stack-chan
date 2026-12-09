import { defineMod } from 'mod-kit'
import Modules from 'modules'
import Time from 'time'
import Timer from 'timer'

const callVolume = 0.1

export default defineMod({
  setup(robot) {
    const { lifecycle, ui } = robot
    const audioCall = robot.connectivity?.audioCall
    if (!audioCall) {
      ui.showBalloon('双方向通話に対応したHostが必要です')
      return
    }
    const config = /** @type {{phoneCall?: {origin: string, deviceToken: string, certificate?: string}}} */ (
      Modules.has('mod/config') ? Modules.importNow('mod/config') : {}
    )
    const endpoint = config.phoneCall
    if (!endpoint?.deviceToken || !/^https:\/\/[a-zA-Z0-9.-]+(:[0-9]+)?$/.test(endpoint.origin)) {
      ui.showBalloon('通話サーバーと端末トークンを設定してください')
      return
    }
    const log = (event, fields = {}) =>
      trace(`[phone-call] ${JSON.stringify({ event, ticks: Time.ticks, ...fields })}\n`)
    const bench = Modules.has('phone-call/bench-answer')
      ? /** @type {typeof import('./bench/answer.js')} */ (
          Modules.importNow('phone-call/bench-answer', true)
        ).createBenchAnswer(() => Time.ticks, Timer)
      : undefined
    let current, listener, unsubscribeIncoming, closingListener
    let stopped = false

    function clearRing(c) {
      c.cancelBenchAnswer?.()
      c.cancelBenchAnswer = undefined
      c.balloon?.[Symbol.dispose]()
      c.balloon = undefined
      c.unsubscribeHead?.()
      c.unsubscribeHead = undefined
      if (c.bellTimer !== undefined) Timer.clear(c.bellTimer)
      c.bellTimer = undefined
    }

    function setMouth(c, value) {
      if (c.mouth === value) return
      c.mouth = value
      try {
        robot.face.setMouthOpen(value, true)
        if (value && !c.mouthSeen) {
          c.mouthSeen = true
          log('first-mouth-open', { id: c.id })
        }
      } catch {
        log('mouth-render-error', { id: c.id })
      }
    }

    function dismiss(c) {
      if (current !== c) return
      current = undefined
      clearRing(c)
      c.button?.[Symbol.dispose]()
      c.unsubscribeIncomingState?.()
      c.unsubscribeSessionState?.()
      c.unsubscribePlayback?.()
      if (c.mouth) setMouth(c, 0)
      c.resumeFace?.()
    }

    function closeListener() {
      if (closingListener) return closingListener
      const owned = listener
      listener = undefined
      unsubscribeIncoming?.()
      unsubscribeIncoming = undefined
      if (!owned) return
      closingListener = owned.close().finally(() => {
        closingListener = undefined
      })
      return closingListener
    }

    async function end(c) {
      if (current !== c) return
      dismiss(c)
      if (c.session) return c.session.close()
      const result = await closeListener()
      if (!stopped && (!result || result.ok)) listen()
    }

    function ring(incoming) {
      if (stopped || current) return
      const c = { id: incoming.id, mouth: 0, answering: false, connected: false }
      current = c
      const isRinging = () => current === c && !c.answering
      const unsubscribe = incoming.subscribeState((state) => {
        if (state === 'closed' && !c.session) dismiss(c)
      })
      if (!isRinging()) {
        unsubscribe()
        return
      }
      c.unsubscribeIncomingState = unsubscribe

      const panel = robot.input?.touchPanel
      const camera = incoming.cameraAvailable === true
      const answerLabel = camera ? '首操作とカメラ共有を許可して応答' : '首操作を許可して応答'
      c.balloon = ui.showBalloon(
        panel
          ? camera
            ? '着信です。頭をタップすると通話・首操作・カメラ共有を許可します'
            : '着信です。頭をタップすると通話と首操作を許可します'
          : `着信です。「${answerLabel}」を押してください`,
      )

      async function answer(source) {
        if (!isRinging()) return
        c.answering = true
        log('answer-input', { id: c.id, source })
        clearRing(c)
        c.button[Symbol.dispose]()
        c.button = ui.drawer.addDrawerButton({
          key: 'phone-call:end',
          label: '通話終了',
          callback: () => end(c),
        })
        ui.closeDrawer()
        c.resumeFace = ui.pauseFaceMotion?.()
        await c.bell
        if (current !== c) return

        const accepted = await incoming.accept({ neckControl: true, ...(camera && { camera: true }) })
        if (!accepted.ok) {
          log('answer-error', { id: c.id, code: accepted.error.code })
          dismiss(c)
          return
        }
        const session = accepted.value
        if (current !== c) {
          await session.close()
          return
        }
        c.session = session
        bench?.exerciseSession?.(session)
        const releaseState = session.subscribeState(({ state }) => {
          if (state === 'closed') dismiss(c)
          else c.connected = state === 'connected'
        })
        if (current !== c) {
          releaseState()
          return
        }
        c.unsubscribeSessionState = releaseState
        c.unsubscribePlayback = session.subscribePlaybackLevel((level) => {
          if (current !== c || !c.connected) return
          setMouth(c, Math.min(10, Math.round((level * 32768) / (200 * callVolume))) / 10)
        })
      }

      c.button = ui.drawer.addDrawerButton({
        key: 'phone-call:answer',
        label: answerLabel,
        callback: () => answer('drawer'),
      })
      let pressed = false
      c.unsubscribeHead = panel?.subscribe((event) => {
        if (event.gesture === 'press') pressed = true
        if (event.gesture === 'release') {
          if (pressed && event.tap) void answer('head')
          pressed = false
        }
      })
      let highNote = false
      function ringTone() {
        c.bellTimer = undefined
        if (!isRinging()) return
        const frequency = highNote ? 880 : 660
        highNote = !highNote
        c.bell = robot.audio
          .tone(frequency, 160, 0.2)
          .then((result) => {
            if (!result.ok) log('ring-tone-error', { id: c.id })
            else if (!c.tonePlayed) {
              c.tonePlayed = true
              log('first-tone-played', { id: c.id, frequency })
            } else if (!c.ringPairPlayed && frequency === 880) {
              c.ringPairPlayed = true
              log('ring-pair-played', { id: c.id, frequency })
            }
          })
          .catch(() => log('ring-tone-error', { id: c.id }))
        void c.bell.then(() => {
          if (isRinging()) c.bellTimer = Timer.set(ringTone, highNote ? 65 : 900)
        })
      }
      c.cancelBenchAnswer = bench?.schedule(() => {
        if (!isRinging()) return
        log('bench-auto-answer', { id: c.id })
        void answer('bench')
      })
      ringTone()
    }

    function listen() {
      const opened = audioCall.listen({ endpoint })
      if (!opened.ok) {
        log('listen-error', { code: opened.error.code })
        ui.showBalloon('着信を待ち受けできませんでした')
        return
      }
      const owned = opened.value
      listener = owned
      unsubscribeIncoming = owned.subscribeIncoming((incoming) => {
        if (listener === owned) ring(incoming)
      })
    }

    lifecycle.onClose(async () => {
      stopped = true
      bench?.close()
      if (current) dismiss(current)
      await closeListener()
    })
    listen()
  },
})
