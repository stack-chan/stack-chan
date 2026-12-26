const pcm = { encoding: 'pcm_s16le', sampleRate: 16000, channels: 1 }

// startPtt starts held. The SDK bridge must gate response IDs before exposing
// a PCM source and retain the originating press number across asynchronous delivery.
export function musePttConversation(startPtt, onRemoteEnd = () => {}) {
  let finalizing = false
  function endCall(call) {
    // The transport detaches media synchronously and bounds the wait for its
    // acknowledgement. Keep redial blocked without retaining the audio lease.
    finalizing = true
    let result
    try {
      result = call.end()
    } catch {
      result = 'unknown'
    }
    void Promise.resolve(result)
      .catch(() => 'unknown')
      .then((status) => {
        finalizing = false
        onRemoteEnd(status === 'confirmed' ? 'confirmed' : 'unknown')
      })
      .catch(() => {})
  }
  return {
    audio: { input: [pcm], output: [pcm], duplex: 'half', playback: 'buffered' },
    capabilities: {
      interruption: 'local-only',
      interruptionReuse: 'reusable',
      historyRepair: 'restart',
      textInput: false,
      imageInput: false,
      inputRoles: [],
      turnControl: 'provider',
      submitCompletion: 'unavailable',
    },
    async open({ media: ports, signal, history = [], onEvent }) {
      if (finalizing) throw Object.assign(new Error('Muse is ending a call'), { code: 'device_busy' })
      if (history.length || signal.aborted) throw new Error('Cannot open Muse call')
      const { input, output, media } = ports
      const options = { signal, budget: output.budget }
      let call, capture, playback, closing
      let turnId
      let held = false
      let press = 0
      let continuation = 0
      let generation = 0
      let failed = false
      const inactive = () => failed || closing || signal.aborted
      function fail() {
        if (inactive()) return
        failed = true
        onEvent({ type: 'error', code: 'provider_closed', fatal: true })
      }
      async function flush(origin) {
        if (origin !== press) return []
        const pending = playback
        playback = undefined
        const receipts = await output.fence(++generation)
        if (pending) await (await pending.catch(() => undefined))?.close()
        return receipts
      }
      async function interrupt() {
        const interrupted = turnId
        turnId = undefined
        const receipts = await flush(press)
        if (interrupted) onEvent({ type: 'turn.ended', turnId: interrupted, status: 'interrupted' })
        return { playback: receipts, remote: 'unknown', history: 'conservative' }
      }
      async function reply(origin, source, late = false) {
        if (inactive() || held || origin !== press || playback) return
        if (!turnId) {
          if (!late) return
          turnId = `${call.id}/${press}/${++continuation}`
          onEvent({ type: 'turn.started', turnId })
        }
        const id = turnId
        const epoch = generation
        try {
          const sink = output.begin(id, epoch)
          playback = media.connect(source, sink, options)
          const link = await playback
          await link.done
          if (inactive() || epoch !== generation) return
          const receipt = await output.finish(id)
          if (inactive() || epoch !== generation) return
          playback = undefined
          turnId = undefined
          onEvent({ type: 'output.playback', receipt })
          const status = receipt.state === 'played' ? 'completed' : receipt.state
          onEvent({ type: 'turn.ended', turnId: id, status })
          if (status === 'failed') fail()
        } catch {
          if (epoch === generation) fail()
        }
      }
      return {
        get id() {
          return call?.id ?? 'muse-pending'
        },
        async submit() {
          throw Object.assign(new Error('Voice only'), { code: 'unsupported_capability' })
        },
        async setInputEnabled(enabled) {
          if (inactive() || enabled === held) return
          held = enabled
          try {
            if (!held) {
              call.setTalking(false, press)
              return
            }
            await interrupt()
            if (inactive()) return
            press++
            if (call) call.setTalking(true, press)
            else {
              call = startPtt({
                press,
                reply,
                empty(origin) {
                  if (inactive() || origin !== press || held || playback || !turnId) return
                  onEvent({ type: 'turn.ended', turnId, status: 'failed' })
                  turnId = undefined
                },
                flush: async (origin) => (inactive() ? [] : flush(origin)),
                ended: fail,
                signal,
              })
              capture = media.connect(input, call.input, options)
              const link = await capture
              link.done.catch(fail)
            }
            if (!inactive()) {
              turnId = call.id + '/' + press
              onEvent({ type: 'turn.started', turnId })
            }
          } catch (error) {
            fail()
            throw error
          }
        },
        interrupt,
        close() {
          closing ??= Promise.resolve().then(async () => {
            try {
              await interrupt()
            } finally {
              try {
                if (capture) await (await capture.catch(() => undefined))?.close()
              } finally {
                if (call) endCall(call)
              }
            }
            return { reason: 'aborted', remoteFinalization: call ? 'unknown' : 'not-required' }
          })
          return closing
        },
      }
    },
  }
}
