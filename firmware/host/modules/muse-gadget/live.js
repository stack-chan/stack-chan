import { museSessionId } from 'muse-session-id'
import { voiceBuffers } from 'muse-voice-buffers'
import { musePttConversation } from 'muse-voice-call'
import RNG from 'rng'
import { createPcmSink, createPcmSource, mono } from 'stackchan/voice/media'
import Timer from 'timer'
import Worker from 'worker'

const format = mono(16000)

export function createLiveAccount() {
  const worker = new Worker('museVoice', {
    static: 512 * 1024,
    chunk: { initial: 64 * 1024, incremental: 8192 },
    heap: { initial: 1024, incremental: 256 },
    stack: 1024,
    nativeStack: 40 * 1024,
    priority: 4,
    core: 1,
  })
  let prepared,
    complete,
    notify,
    closing = false,
    closed = false
  const ready = new Promise((resolve) => {
    prepared = resolve
  })
  const done = new Promise((resolve) => {
    complete = resolve
  })
  worker.onmessage = (state) => {
    if (closed) return
    if (state === 'prepared') return prepared({ prepared: true })
    if (state !== 'confirmed' && state !== 'unknown') return notify?.(state)
    closed = true
    prepared({ prepared: false })
    worker.terminate()
    complete(state)
  }
  return {
    connectApproved() {
      worker.postMessage('prepare')
      return ready
    },
    start(message, diagnostic) {
      notify = diagnostic
      worker.postMessage(message)
      return done
    },
    close() {
      if (!closed && !closing) {
        closing = true
        worker.postMessage('close')
      }
      return done
    },
  }
}

export function createMuseLive(account, deviceId, diagnostic, onFinish) {
  return musePttConversation(
    (callbacks) => {
      const id = museSessionId(new Uint8Array(RNG.get(16)))
      const audio = voiceBuffers()
      let press = callbacks.press
      let held = true
      let source, writing, timer
      let local = false
      let tail = 0
      let buffer = new Uint8Array(4092)

      function discard() {
        source?.end()
        if (writing) buffer = new Uint8Array(4092)
        source = writing = undefined
        tail = 0
      }
      function supply(remaining) {
        if (held || local || writing) return
        if (audio.takeFlush() === press) {
          discard()
          void callbacks.flush(press).catch(callbacks.ended)
          return
        }
        const size = audio.read(press, buffer)
        if (size === null) tail = Date.now() + 300
        if (!size) {
          if (tail && Date.now() >= tail) {
            if (!source) callbacks.empty(press)
            discard()
          }
          return
        }
        if (tail) tail = Date.now() + 300
        if (!source) {
          source = createPcmSource(format)
          void callbacks.reply(press, source.output)
        }
        const current = source
        const bytes = size === buffer.length ? buffer : buffer.subarray(0, size)
        writing = current
          .push(bytes)
          .then(() => {
            if (source !== current) return
            writing = undefined
            if (remaining > 1) supply(remaining - 1)
          })
          .catch(() => {
            if (source === current) callbacks.ended()
          })
      }
      const input = createPcmSink(format, (bytes) => {
        if (held && !local) audio.capture(bytes)
      })
      audio.talk(press, true)
      const done = account.start({ id, deviceId, shared: audio.shared }, diagnostic)
      timer = Timer.repeat(() => supply(4), 10)
      void done.then(() => {
        if (!local) callbacks.ended()
      })
      return {
        id,
        input,
        setTalking(value, next) {
          held = value
          press = next
          if (held) {
            discard()
            audio.discard()
          }
          audio.talk(press, held)
        },
        end() {
          local = true
          Timer.clear(timer)
          discard()
          audio.stop()
          onFinish(done)
          return done
        },
      }
    },
    (state) => diagnostic('remote_end_' + state),
  )
}
