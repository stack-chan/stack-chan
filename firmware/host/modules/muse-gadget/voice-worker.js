import MuseAccountNative from 'muse-account-native'
import { AccountSession } from 'muse-pairing-native'
import MusePttCore from 'muse-ptt-core'
import { voiceBuffers } from 'muse-voice-buffers'
import TextDecoder from 'text/decoder'
import Timer from 'timer'

const END_CALL = 1,
  HALF_CLOSE = 2,
  RESET_MEDIA = 4,
  RESET_END = 8
const FLUSH = 16,
  READY = 32,
  ENDED = 64

let account, core, transport, timer, audio
let phase = 'idle'
let confirmed = false
let deadline, id, deviceId
let answer = ''
let status = 0
let turn = 1
let retryAt = 0
let retries = 0
let pendingEnd, endBody
let requested = false
let mediaStream = 1
let endStream = 3

function admit() {
  if (audio.stopped()) return finish()
  const body = core.begin(id, deviceId)
  phase = 'media'
  requested = true
  transport.voiceRequest(mediaStream, id, body)
}

function finish() {
  if (phase === 'closed') return
  phase = 'closed'
  if (timer !== undefined) Timer.clear(timer)
  try {
    if (requested && !confirmed && !(status >= 400 && status < 500)) {
      // The server may have accepted the request even if the socket died
      // before READY. Keep only its bounded end-call body in the controller.
      self.postMessage({ pendingEnd: endBody ?? core.endBody() })
    }
  } finally {
    try {
      transport?.close()
    } finally {
      core?.close()
      account?.close()
      self.postMessage(confirmed ? 'confirmed' : 'unknown')
    }
  }
}

function actions(bits) {
  if (bits & RESET_MEDIA) transport.resetStream(mediaStream)
  if (bits & RESET_END) transport.resetStream(endStream)
  if (bits & END_CALL) {
    phase = 'ending'
    endBody = core.endBody()
    transport.endCall(endStream, endBody)
  }
  if (bits & HALF_CLOSE) transport.bodyChunk(mediaStream, new ArrayBuffer(0), true)
  if (bits & FLUSH) audio.flush(Math.abs(turn))
  if (bits & READY) self.postMessage('call_ready')
  if (bits & ENDED) finish()
}

function packet(data) {
  // A gateway rejection precedes admission. Never replay a sent call request.
  if (data === 4 && phase === 'connecting' && retries < 2) {
    transport.close()
    transport = undefined
    phase = 'retry'
    retryAt = Date.now() + 500 * ++retries
    self.postMessage('gateway_retry')
    return
  }
  if (data === 3) return finish()
  if (phase === 'connecting' && data === 1) {
    phase = 'handshake'
    return transport.start()
  }
  if (typeof data === 'number') return finish()
  if (phase === 'handshake') {
    transport.handshake(data)
    if (audio.stopped()) return finish()
    if (!pendingEnd) return admit()
    phase = 'recovering'
    deadline = Date.now() + 3000
    transport.endCall(1, pendingEnd)
    return
  }
  const frame = transport.receiveVoice(data, core)
  if (typeof frame === 'number') {
    if (frame) actions(frame)
  } else if (
    frame &&
    (phase === 'recovering' ? frame.stream === 1 : phase === 'ending' && frame.stream === endStream)
  ) {
    if (frame.kind === 2) status = frame.status
    if (answer.length + frame.body.byteLength > 4096) return finish()
    answer += new TextDecoder().decode(frame.body)
    if (frame.end || frame.kind === 4) {
      let accepted = false
      if (frame.kind !== 4 && status >= 200 && status < 300) {
        const result = JSON.parse(answer)
        accepted =
          (result.ok === true || result.result?.ok === true) && result.ok !== false && result.result?.ok !== false
      }
      if (phase === 'recovering') {
        // A 4xx is final for that ID according to the SDK, but not confirmation.
        if (!accepted && !(status >= 400 && status < 500)) return finish()
        self.postMessage({ pendingEnd: undefined })
        pendingEnd = undefined
        status = 0
        answer = ''
        mediaStream = 3
        endStream = 5
        return admit()
      }
      confirmed = accepted
      actions(core.ack())
    }
  }
}

function pump() {
  try {
    if (phase === 'closed') return
    if (audio.stopped()) {
      if (phase === 'media') actions(core.hangup())
      else if (phase !== 'ending') return finish()
    }
    if (phase === 'closed') return
    if (phase !== 'ending') turn = audio.transfer(core)
    if (phase === 'retry') {
      if (Date.now() > deadline) return finish()
      if (Date.now() < retryAt) return
      phase = 'connecting'
      transport = new MuseAccountNative(account, undefined, 'hatch-web', true)
    }
    for (let i = 0; i < 8; i++) {
      const data = transport.pollVoice()
      if (data === undefined) break
      packet(data)
      if (phase === 'closed' || phase === 'retry') return
    }
    if (phase === 'connecting' || phase === 'handshake' || phase === 'recovering') {
      if (Date.now() > deadline) finish()
      return
    }
    actions(core.poll())
    if (phase !== 'media' || audio.stopped()) return
    if (turn < 0) audio.publish(core, -turn)
    core.send(transport)
  } catch {
    self.postMessage('call_media_failed')
    finish()
  }
}

self.onmessage = async (message) => {
  try {
    if (message === 'close') return finish()
    if (phase === 'idle') {
      phase = 'preparing'
      account = AccountSession.restore()
      const result = await account.connectApproved(account.generation)
      if (phase === 'closed') return
      if (!result?.prepared) return finish()
      phase = 'prepared'
      self.postMessage('prepared')
      return
    }
    if (phase !== 'prepared') return finish()
    audio = voiceBuffers(message.shared)
    if (audio.stopped()) return finish()
    id = message.id
    deviceId = message.deviceId
    pendingEnd = message.pendingEnd
    core = new MusePttCore()
    phase = 'connecting'
    deadline = Date.now() + 20000
    transport = new MuseAccountNative(account, undefined, 'hatch-web', true)
    timer = Timer.repeat(pump, 10)
  } catch {
    finish()
  }
}
