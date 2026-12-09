import { defineMod } from 'mod-kit'
import Modules from 'modules'
import { createNeck } from 'phone-call/neck'
import Time from 'time'
import Timer from 'timer'

const callVolume = 0.1

function startError(error) {
  const message = error?.message
  if (['device_busy', 'unsupported_capability', 'cancelled'].includes(error?.code)) return error.code
  if (/^Signaling HTTP [1-5][0-9]{2}$/.test(message)) return message
  const known = [
    'HTTPS request timed out',
    'HTTPS request capacity',
    'Audio device busy',
    'Cannot open CoreS3 duplex audio',
    'CoreS3 amplifier unavailable',
    'Realtime media initialization failed',
    'Realtime codec registration failed',
    'No memory for audio lease',
    'No memory for WebRTC task',
    'Invalid audio lease',
    'Transport cannot start',
    'Expected a CoreS3 WebRTC audio lease',
  ]
  return known.includes(message) ? message : 'unclassified'
}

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
    const bench = Modules.has('phone-call/bench-answer')
      ? /** @type {typeof import('./bench/answer.js')} */ (
          Modules.importNow('phone-call/bench-answer', true)
        ).createBenchAnswer(() => Time.ticks, Timer)
      : undefined
    let current, pollTimer, teardown
    let stopped = false
    let polling = false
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
    function schedulePoll() {
      if (!stopped && !polling && pollTimer === undefined && !teardown && !current?.answered)
        pollTimer = Timer.set(poll, 1000)
    }
    function loseControl(c, reason) {
      if (current !== c || c.controlLost) return
      c.controlLost = true
      stopNeck(c, reason)
      if (c.watchdog !== undefined) Timer.clear(c.watchdog)
      let previous = c.peer.stats.renderedSamples
      let misses = 0
      async function check() {
        let state
        try {
          state = (await post(path(c, 'media-status'))).state
        } catch {}
        if (current !== c) return
        const samples = c.peer.stats.renderedSamples
        misses = samples === previous && state !== 'active' ? misses + 1 : 0
        previous = samples
        if (state === 'ended' || misses >= 4) return fail(c, state === 'ended' ? 'caller-end' : 'peer-timeout')
        c.watchdog = Timer.set(check, 2500)
      }
      c.watchdog = Timer.set(check, 2500)
    }
    function watchPeer(c) {
      if (c.controlLost) return
      if (c.watchdog !== undefined) Timer.clear(c.watchdog)
      c.watchdog = Timer.set(() => loseControl(c, 'ping-timeout'), 10000)
    }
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
    function close(c, notify, reason) {
      if (!c || current !== c) return teardown
      current = undefined
      if (c.watchdog !== undefined) Timer.clear(c.watchdog)
      clearRing(c)
      c.button?.[Symbol.dispose]()
      if (c.mouth) setMouth(c, 0)
      const stoppedNeck = c.neck?.close()
      if (c.lease) void c.lease.setInputEnabled(false).catch(() => {})
      log('end', { id: c.id, reason })
      teardown = (async () => {
        try {
          await c.starting?.catch(() => {})
          await c.bell
        } finally {
          try {
            await c.peer?.close()
            if (c.peer) log('audio', c.peer.stats)
          } finally {
            try {
              await c.lease?.close()
              await stoppedNeck
            } finally {
              try {
                c.performance?.close()
              } finally {
                c.resumeFace?.()
              }
            }
            if (notify) await post(path(c, 'end')).catch(() => log('end-notify-failed', { id: c.id }))
          }
        }
      })()
      const finished = () => {
        teardown = undefined
        schedulePoll()
      }
      teardown.then(finished, () => {
        log('close-error', { id: c.id, reason })
        finished()
      })
      return teardown
    }
    function fail(c, reason) {
      if (current !== c) return
      void close(c, true, reason)
    }
    function stopNeck(c, reason) {
      if (c.neckFailed) return
      c.neckFailed = true
      log('neck-disabled', { id: c.id, reason })
      void c.neck?.close().catch(() => log('neck-close-error', { id: c.id }))
    }
    function handle(c, event) {
      if (current !== c) return
      if (event.type === 'offer') {
        void post(path(c, 'offer'), { sdp: event.sdp }).catch(() => fail(c, 'offer-post'))
      } else if (event.type === 'message') {
        if (event.data.length > 256 || !c.answered) return
        let msg
        try {
          msg = JSON.parse(event.data)
        } catch {
          return
        }
        if (msg?.callId !== c.id) return
        if (msg.type === 'ping') {
          try {
            watchPeer(c)
            c.peer.send(JSON.stringify({ type: 'pong', callId: c.id }))
            if (!c.pingSeen) {
              c.pingSeen = true
              log('first-ping', { id: c.id })
              try {
                c.performance?.connected()
              } catch {
                log('qos-connected-error', { id: c.id })
              }
            }
          } catch {
            loseControl(c, 'pong-send')
          }
        } else if (msg.type === 'end') fail(c, 'caller-end')
        else if (!c.neckFailed) void c.neck.receive(msg).catch(() => stopNeck(c, 'neck-command'))
      } else if (event.type === 'control-disconnected') loseControl(c, 'control-disconnected')
      else if (event.type === 'disconnected') fail(c, 'peer-disconnected')
      else if (event.type === 'error') {
        log('peer-error', { id: c.id, stage: event.stage, code: event.code })
        fail(c, 'transport-error')
      }
    }
    async function start(c) {
      c.stage = 'pause-face'
      c.resumeFace = ui.pauseFaceMotion?.()
      c.stage = 'performance'
      c.performance = robot.conversation?.openRealtimePerformance?.()
      c.stage = 'signaling-accept'
      await post(path(c, 'accept'))
      c.stage = 'ring-tone'
      await c.bell
      if (current !== c) return
      log('local-answer', { id: c.id })
      c.stage = 'audio-acquire'
      c.lease = await microphone.runtime.acquire(microphone, speaker, fullDuplexAudioRequirements, {
        budget: { maxBufferedBytes: 131072, maxBufferedMs: 1000 },
        signal: lifecycle.signal,
        onLevel({ direction, value }) {
          if (direction !== 'output' || current !== c || !c.answered) return
          setMouth(c, Math.min(10, Math.round((value * 32768) / (200 * callVolume))) / 10)
        },
      })
      if (current !== c) return
      c.stage = 'audio-volume'
      c.lease.setVolume(callVolume)
      c.stage = 'transport-create'
      c.peer = new Transport((event) => handle(c, event), borrowLiveAudio(c.lease.input, c.lease.output))
      c.neck = createNeck({
        callId: c.id,
        motion,
        readVerticalAngularSpeed: () => robot.input.imu?.readVerticalAngularSpeed?.(),
        yawFault: (seq, reason) => {
          try {
            c.peer.send(JSON.stringify({ type: 'yaw-fault', callId: c.id, seq, reason }))
          } catch {
            loseControl(c, 'fault-send')
          }
        },
        onFault: () => stopNeck(c, 'neck-release'),
        now: () => Time.ticks,
        elapsed: (a, b) => Time.delta(a, b),
        arm: (fn, ms) => Timer.set(fn, ms),
        cancel: (t) => Timer.clear(t),
        log: (event, seq, reason) => log(event, { id: c.id, seq, reason }),
        observe(seq, before, target, after) {
          const deg = (radians) => (radians === undefined ? undefined : Math.round((radians * 1800) / Math.PI) / 10)
          log('motion-feedback', {
            id: c.id,
            seq,
            yawBefore: deg(before.y),
            yawTarget: deg(target.y),
            yawAfter: deg(after.y),
            pitchBefore: deg(before.p),
            pitchTarget: deg(target.p),
            pitchAfter: deg(after.p),
          })
        },
        receipt(seq) {
          try {
            c.peer.send(JSON.stringify({ type: 'receipt', callId: c.id, seq, deviceTicks: Time.ticks }))
          } catch {
            log('receipt-send-failed', { id: c.id, seq })
          }
        },
        ack: (seq, applied, reason) =>
          c.peer.send(JSON.stringify({ type: 'ack', callId: c.id, seq, applied, reason, deviceTicks: Time.ticks })),
      })
      c.stage = 'transport-start'
      c.peer.start({ audioWithoutControl: true })
    }
    function ring(id) {
      const c = { id, mouth: 0, ringing: true }
      current = c
      const panel = robot.input?.touchPanel
      c.balloon = ui.showBalloon(
        panel ? '着信です。頭をタップして応答' : '着信です。メニューの「応答」を押してください',
      )
      function answer(source) {
        if (current !== c || !c.ringing || stopped) return
        c.ringing = false
        log('answer-input', { id, source })
        clearRing(c)
        c.button[Symbol.dispose]()
        c.button = ui.drawer.addDrawerButton({
          key: 'phone-call:end',
          label: '通話終了',
          callback: () => close(c, true, 'local-end'),
        })
        ui.closeDrawer()
        c.starting = start(c)
        void c.starting.catch((error) => {
          log('start-error', { id, stage: c.stage, cause: startError(error) })
          fail(c, 'start')
        })
      }
      c.button = ui.drawer.addDrawerButton({
        key: 'phone-call:answer',
        label: '応答',
        callback: () => answer('drawer'),
      })
      let pressed = false
      c.unsubscribeHead = panel?.subscribe((event) => {
        if (event.gesture === 'press') pressed = true
        if (event.gesture === 'release') {
          if (pressed && event.tap) answer('head')
          pressed = false
        }
      })
      let highNote = false
      function ringTone() {
        c.bellTimer = undefined
        if (current !== c || !c.ringing) return
        const frequency = highNote ? 880 : 660
        highNote = !highNote
        c.bell = robot.audio
          .tone(frequency, 160, 0.2)
          .then((result) => {
            if (!result.ok) log('ring-tone-error', { id })
            else if (!c.tonePlayed) {
              c.tonePlayed = true
              log('first-tone-played', { id, frequency })
            } else if (!c.ringPairPlayed && frequency === 880) {
              c.ringPairPlayed = true
              log('ring-pair-played', { id, frequency })
            }
          })
          .catch(() => log('ring-tone-error', { id }))
        void c.bell.then(() => {
          if (current === c && c.ringing) c.bellTimer = Timer.set(ringTone, highNote ? 65 : 900)
        })
      }
      c.cancelBenchAnswer = bench?.schedule(() => {
        if (current !== c || !c.ringing || stopped) return
        log('bench-auto-answer', { id })
        answer('bench')
      })
      ringTone()
    }
    async function poll() {
      pollTimer = undefined
      if (stopped || current?.answered || teardown || polling) return
      polling = true
      const before = current
      try {
        const state = await post('/api/poll')
        if (stopped || current !== before) return
        if (current && current.id !== state.id) await close(current, false, 'signaling-ended')
        if (stopped) return
        if (!current && state.state === 'ringing') ring(state.id)
        if (current?.peer && state.state === 'answered' && !current.answered) {
          current.peer.acceptAnswer(state.answer)
          current.answered = true
          watchPeer(current)
          log('answer-sdp', { id: current.id })
        }
      } catch {
        if (before) fail(before, 'poll-or-answer')
      } finally {
        polling = false
        schedulePoll()
      }
    }
    lifecycle.onClose(() => {
      stopped = true
      bench?.close()
      if (pollTimer !== undefined) Timer.clear(pollTimer)
      return close(current, true, 'mod-close')
    })
    void poll()
  },
})
