import { borrowLiveAudio, openRealtimeAudioLease } from 'realtimeConversation/audioLease'
import Transport from 'realtimeConversation/transport'
import settings from 'dock-rtc-settings'
import { Request } from 'http'
import { defineMod } from 'mod-kit'
import * as Piu from 'piu/MC'
import Timer from 'timer'

const { Behavior, Container, Label, Skin, Style } = Piu

class Hold extends Behavior {
  onCreate(_, edge) {
    this.edge = edge
  }
  onTouchBegan(view, id, x, y, ticks) {
    if (this.id !== undefined) return
    this.id = id
    view.captureTouch(id, x, y, ticks)
    this.edge('start')
  }
  onTouchEnded(_, id) {
    this.release(id, 'finish')
  }
  onTouchCancelled(_, id) {
    this.release(id, 'cancel')
  }
  release(id, action) {
    if (this.id !== id) return
    this.id = undefined
    this.edge(action)
  }
}

export default defineMod({
  setup(robot) {
    let session,
      retry,
      disposed = false
    const label = new Label(null, {
      left: 0,
      right: 0,
      top: 0,
      bottom: 0,
      style: new Style({ font: 'k8x12-12', color: 'white', horizontal: 'center' }),
      string: 'WiFi ...',
    })
    const view = new Container(edge, {
      width: 196,
      height: 40,
      bottom: 2,
      active: true,
      Behavior: Hold,
      skin: new Skin({ fill: ['#263746', '#ae3737'] }),
      contents: [label],
    })
    robot.ui.addEffect(view)
    const resumeMotion = robot.ui.pauseFaceMotion()
    let mouth = 0
    robot.face.setMouthOpen(0, true)
    function showMouth(value) {
      if (value === mouth) return
      mouth = value
      robot.face.setMouthOpen(value, true)
    }
    function status(text) {
      robot.log.info('[dock-rtc] ' + text)
      label.string = text
    }
    function send(s, type, data) {
      s.peer.send(JSON.stringify({ label: 'rtvi-ai', type, id: String(++s.seq), data }))
    }
    function edge(action, source = 'touch') {
      const s = session
      if (!s?.ready || s.closing) return
      try {
        if (action === 'start') {
          if (s.turn) return
          s.owner = source
          s.turn = 'ptt-' + s.prefix + '-' + ++s.counter
        } else {
          if (!s.turn || s.owner !== source) return
          s.native.setInput(false)
        }
        const type = 'ptt.' + action
        const payload = { schema: 'stackchan.event.v1', source: 'button', turnId: s.turn, type }
        send(s, 'ui-event', { event: 'stackchan.' + type, payload })
        if (action === 'start') {
          s.native.setInput(true)
          const turn = s.turn
          s.limit = Timer.set(() => {
            if (session === s && turn === s.turn) edge('cancel', source)
          }, 30000)
          view.state = 1
          status('Recording')
        } else {
          Timer.clear(s.limit)
          s.owner = undefined
          s.limit = s.turn = undefined
          view.state = 0
          status('Hold to talk')
        }
      } catch {
        void close(s, 'PTT error')
      }
    }
    const unsubscribe = robot.input.button?.a?.subscribe((event) =>
      edge(event.pressed ? 'start' : 'finish', 'button-a'),
    )
    function close(s, reason) {
      if (!s.closing) {
        // Set the promise before any native callback can re-enter cleanup.
        s.closing = Promise.resolve().then(() => teardown(s, reason))
      }
      return s.closing
    }
    async function teardown(s, reason) {
      showMouth(0)
      if (!disposed) status(reason)
      view.state = 0
      for (const timer of [s.limit, s.timeout, s.open]) if (timer !== undefined) Timer.clear(timer)
      try {
        s.request?.close()
      } catch {
        robot.log.info('[dock-rtc] Offer already closed')
      }
      s.native?.setInput(false)
      try {
        await s.peer?.close()
      } finally {
        try {
          await s.audio?.close()
        } finally {
          s.performance?.close()
          session = undefined
          if (!disposed) retry = Timer.set(connect, 4000)
        }
      }
    }
    function signal(s, sdp) {
      status('Offer')
      const req = new Request({
        address: settings.host,
        port: settings.port,
        method: 'POST',
        path: '/offer',
        headers: ['Authorization', 'Bearer ' + settings.token, 'Content-Type', 'application/sdp'],
        body: sdp,
        response: String,
      })
      s.request = req
      let code
      req.callback = (event, value) => {
        if (s.closing) return
        if (event === Request.status) code = value
        if (event === Request.error) void close(s, 'Hub offline')
        if (event !== Request.responseComplete) return
        s.request = undefined
        if (code !== 200 || !value?.startsWith('v=0')) return void close(s, 'Hub ' + code)
        try {
          status('ICE')
          s.peer.acceptAnswer(value)
          s.open = Timer.repeat(() => {
            if (s.closing) return
            try {
              if (!(s.peer.stats.peerEvents & (1 << 8))) return
              Timer.clear(s.open)
              s.open = undefined
              status('RTVI')
              send(s, 'client-ready', { version: '2.5.0', about: { library: 'stackchan' } })
            } catch {
              void close(s, 'RTVI error')
            }
          }, 100)
        } catch {
          void close(s, 'Answer error')
        }
      }
    }
    function receive(s, event) {
      if (s.closing) return
      try {
        if (event.type === 'offer') return signal(s, event.sdp)
        if (event.type !== 'message') return void close(s, event.type + ' ' + (event.stage ?? ''))
        const msg = JSON.parse(event.data)
        if (msg.label !== 'rtvi-ai') return
        if (msg.type === 'bot-ready' && msg.data?.version === '2.5.0' && !s.ready) {
          s.ready = true
          Timer.clear(s.timeout)
          s.timeout = undefined
          s.performance?.connected?.()
          status('Hold to talk')
        } else if (msg.type === 'server-message' && msg.data?.type === 'ptt.status') {
          status(String(msg.data.status).slice(0, 22))
        }
      } catch {
        void close(s, 'Protocol error')
      }
    }
    function connect() {
      retry = undefined
      if (session || disposed) return
      const s = {
        seq: 0,
        counter: 0,
        prefix: Math.floor(Math.random() * 0x100000000)
          .toString(16)
          .padStart(8, '0'),
      }
      session = s
      try {
        status('Connecting')
        s.performance = robot.conversation.openRealtimePerformance?.()
        s.audio = openRealtimeAudioLease({
          budget: { maxBufferedBytes: 131072, maxBufferedMs: 1000 },
          onLevel({ direction, value }) {
            if (direction !== 'output' || s.closing || disposed) return
            showMouth(Math.min(10, Math.round((value * 32768) / 200)) / 10)
          },
        })
        s.native = borrowLiveAudio(s.audio.input, s.audio.output)
        s.native.setInput(false)
        s.audio.setVolume(0.7)
        s.peer = new Transport((event) => receive(s, event), s.native)
        s.timeout = Timer.set(() => void close(s, 'Timeout'), 25000)
        s.peer.start()
      } catch (error) {
        void close(s, String(error.message).slice(0, 24))
      }
    }
    robot.lifecycle.onClose(() => {
      disposed = true
      unsubscribe?.()
      if (retry !== undefined) Timer.clear(retry)
      resumeMotion()
      robot.ui.removeEffect(view)
      if (session) return close(session, 'Stopped')
    })
    robot.connectivity.network.ready.then((result) => {
      if (disposed) return
      if (result.status !== 'connected') return status('WiFi offline')
      connect()
    })
  },
})
