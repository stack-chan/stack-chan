import { defineMod } from 'mod-kit'
import Modules from 'modules'
import { createNeck } from 'phone-call/neck'
import Time from 'time'
import Timer from 'timer'

export default defineMod({
  setup(robot, option) {
    const config = /** @type {{phoneCall?: {origin: string, deviceToken: string, certificate?: string}}} */ (
      Modules.has('mod/config') ? Modules.importNow('mod/config') : {}
    )
    const settings = config.phoneCall
    if (!settings?.deviceToken || !/^https:\/\/[a-zA-Z0-9.-]+(:[0-9]+)?$/.test(settings.origin)) {
      robot.ui.showBalloon('通話サーバーと端末トークンを設定してください')
      return
    }
    if (option.config.driver?.type !== 'm5stackchan' || !Modules.has('realtimeConversation/transport')) {
      robot.ui.showBalloon('M5StackChan CoreS3 用の通話デモです')
      return
    }
    const { borrowLiveAudio, fullDuplexAudioRequirements } =
      /** @type {{ borrowLiveAudio: typeof import('../../../host/modules/realtime-conversation/esp32/audio-lease.js').borrowLiveAudio, fullDuplexAudioRequirements: import('stackchan/voice/contracts').AudioRequirements }} */ (
        Modules.importNow('realtimeConversation/audioLease', true)
      )
    if (!fullDuplexAudioRequirements) {
      robot.ui.showBalloon('双方向通話に対応したHostが必要です')
      return
    }
    const Transport = /** @type {typeof import('../../../host/modules/realtime-conversation/esp32/transport.js')} */ (
      Modules.importNow('realtimeConversation/transport', true)
    ).default
    const request = /** @type {typeof import('../../../host/modules/realtime-conversation/http.js')} */ (
      Modules.importNow('realtimeConversation/http', true)
    ).default
    const { microphone, speaker } = robot.audio
    const { lifecycle, motion, ui } = robot
    const log = (event, fields = {}) =>
      trace(`[phone-call] ${JSON.stringify({ event, ticks: Time.ticks, ...fields })}\n`)
    let current, pollTimer, teardown
    let stopped = false
    const post = async (path, body = {}) => {
      const response = await request(settings.origin + path, {
        method: 'POST',
        headers: { Authorization: `Bearer ${settings.deviceToken}`, 'Content-Type': 'application/json' },
        body: JSON.stringify(body),
        certificate: settings.certificate || undefined,
        timeoutMs: 5000,
      })
      if (!response.ok) throw new Error(`Signaling HTTP ${response.status}`)
      return JSON.parse(await response.text())
    }
    const path = (c, action) => `/api/call/${encodeURIComponent(c.id)}/${action}`
    function close(c, notify) {
      if (!c || current !== c) return teardown
      current = undefined
      c.button?.[Symbol.dispose]()
      const stoppedNeck = c.neck?.close()
      if (c.lease) void c.lease.setInputEnabled(false).catch(() => {})
      log('end', { id: c.id })
      const end = notify ? post(path(c, 'end')).catch(() => {}) : undefined
      teardown = (async () => {
        try {
          await c.starting?.catch(() => {})
        } finally {
          try {
            await c.peer?.close()
            if (c.peer) log('audio', c.peer.stats)
          } finally {
            await c.lease?.close()
            await stoppedNeck
            await end
          }
        }
      })()
      return teardown
    }
    function fail(c) {
      if (current !== c) return
      log('failed', { id: c.id })
      void close(c, true)?.catch(() => log('close-error'))
    }
    function handle(c, event) {
      if (current !== c) return
      if (event.type === 'offer') {
        void post(path(c, 'offer'), { sdp: event.sdp }).catch(() => fail(c))
      } else if (event.type === 'message') {
        if (event.data.length > 256 || !c.answered) return
        let msg
        try {
          msg = JSON.parse(event.data)
        } catch {
          return
        }
        void c.neck.receive(msg).catch(() => fail(c))
      } else if (event.type === 'disconnected' || event.type === 'error') fail(c)
    }
    async function start(c) {
      await post(path(c, 'accept'))
      if (current !== c) return
      log('local-answer', { id: c.id })
      c.lease = await microphone.runtime.acquire(microphone, speaker, fullDuplexAudioRequirements, {
        budget: { maxBufferedBytes: 131072, maxBufferedMs: 1000 },
        signal: lifecycle.signal,
      })
      if (current !== c) return
      c.lease.setVolume(0.1)
      c.peer = new Transport((event) => handle(c, event), borrowLiveAudio(c.lease.input, c.lease.output))
      c.neck = createNeck({
        callId: c.id,
        motion,
        onFault: () => fail(c),
        now: () => Time.ticks,
        elapsed: (a, b) => Time.delta(a, b),
        arm: (fn, ms) => Timer.set(fn, ms),
        cancel: (t) => Timer.clear(t),
        log: (event, seq, reason) => log(event, { id: c.id, seq, reason }),
        ack: (seq, applied) =>
          c.peer.send(JSON.stringify({ type: 'ack', callId: c.id, seq, applied, deviceTicks: Time.ticks })),
      })
      c.peer.start()
    }
    function ring(id) {
      const c = { id }
      current = c
      ui.showBalloon('着信があります。メニューの「応答」で通話します')
      c.button = ui.drawer.addDrawerButton({
        key: 'phone-call:answer',
        label: '応答',
        callback() {
          if (current !== c || c.starting || stopped) return
          c.button[Symbol.dispose]()
          c.button = ui.drawer.addDrawerButton({
            key: 'phone-call:end',
            label: '通話終了',
            callback: () => close(c, true),
          })
          ui.closeDrawer()
          c.starting = start(c)
          void c.starting.catch(() => fail(c))
        },
      })
    }
    async function poll() {
      const before = current
      try {
        await teardown
        if (stopped) return
        const state = await post('/api/poll')
        if (stopped || current !== before) return
        if (current && current.id !== state.id) await close(current, false)
        if (stopped) return
        if (!current && state.state === 'ringing') ring(state.id)
        if (current?.peer && state.state === 'answered' && !current.answered) {
          current.peer.acceptAnswer(state.answer)
          current.answered = true
          log('answer-sdp', { id: current.id })
        }
      } catch {
        if (before) fail(before)
      } finally {
        if (!stopped) pollTimer = Timer.set(poll, 1000)
      }
    }
    lifecycle.onClose(() => {
      stopped = true
      if (pollTimer !== undefined) Timer.clear(pollTimer)
      return close(current, true)
    })
    void poll()
  },
})
