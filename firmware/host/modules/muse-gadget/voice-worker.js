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

function finish() {
  if (phase === 'closed') return
  phase = 'closed'
  if (timer !== undefined) Timer.clear(timer)
  try {
    transport?.close()
  } finally {
    core?.close()
    account?.close()
    self.postMessage(confirmed ? 'confirmed' : 'unknown')
  }
}

function actions(bits) {
  if (bits & RESET_MEDIA) transport.resetStream(1)
  if (bits & RESET_END) transport.resetStream(3)
  if (bits & END_CALL) {
    phase = 'ending'
    transport.endCall(3, core.endBody())
  }
  if (bits & HALF_CLOSE) transport.bodyChunk(1, new ArrayBuffer(0), true)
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
    phase = 'media'
    transport.voiceRequest(1, id, core.begin(id, deviceId))
    return
  }
  const frame = transport.receiveVoice(data, core)
  if (typeof frame === 'number') {
    if (frame) actions(frame)
  } else if (frame?.stream === 3) {
    if (frame.kind === 2) status = frame.status
    if (answer.length + frame.body.byteLength > 4096) return finish()
    answer += new TextDecoder().decode(frame.body)
    if (frame.end || frame.kind === 4) {
      if (frame.kind !== 4 && status >= 200 && status < 300) {
        const result = JSON.parse(answer)
        confirmed =
          (result.ok === true || result.result?.ok === true) && result.ok !== false && result.result?.ok !== false
      }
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
    if (phase === 'connecting' || phase === 'handshake') {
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
    core = new MusePttCore()
    phase = 'connecting'
    deadline = Date.now() + 20000
    transport = new MuseAccountNative(account, undefined, 'hatch-web', true)
    timer = Timer.repeat(pump, 10)
  } catch {
    finish()
  }
}
