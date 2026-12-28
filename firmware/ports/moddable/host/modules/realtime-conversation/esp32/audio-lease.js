import Timer from 'timer'

class NativeAudio extends Native('xs_live_audio_lease_destructor') {
  constructor(preparedTransport) {
    super()
    this.preparedTransport = preparedTransport
    if (preparedTransport) native('xs_live_audio_lease_adopt').call(this, preparedTransport)
    else native('xs_live_audio_lease_open').call(this)
  }
  setInput(enabled) {
    native('xs_live_audio_lease_input').call(this, enabled)
  }
  setVolume(gain) {
    native('xs_live_audio_lease_volume').call(this, gain)
  }
  stopCue() {
    return native('xs_live_audio_lease_stop_cue').call(this)
  }
  cuePending() {
    return native('xs_live_audio_lease_cue_pending').call(this)
  }
  fence(discard) {
    native('xs_live_audio_lease_fence').call(this, discard)
  }
  quiet() {
    return native('xs_live_audio_lease_quiet').call(this)
  }
  close() {
    native('xs_live_audio_lease_close').call(this)
  }
}

const handles = new WeakMap()
const preparedTransports = new WeakMap()
const pcm = (sampleRate) => Object.freeze({ encoding: 'pcm_s16le', channels: 1, sampleRate })
export const liveAudioRequirements = Object.freeze({
  input: [pcm(16000)],
  output: [pcm(16000)],
  duplex: 'half',
  nativeBackend: 'gpt-live-webrtc',
})
export function preparedAudioRequirements(transport) {
  const requirements = Object.freeze({ ...liveAudioRequirements })
  preparedTransports.set(requirements, transport)
  return requirements
}

export function borrowLiveAudio(input, output) {
  const entry = handles.get(input)
  if (!entry || entry.output !== output) throw new Error('Expected a CoreS3 WebRTC audio lease')
  return entry.native
}

export function openRealtimeAudioLease({ budget, signal, onLevel, requirements }) {
  if (signal?.aborted) throw signal.reason ?? new Error('Audio acquisition cancelled')
  if (!(budget.maxBufferedBytes >= 131072 && budget.maxBufferedMs >= 1000))
    throw new RangeError('CoreS3 WebRTC requires a 128 KiB, 1000 ms media budget')
  const amp = globalThis.amp
  if (!amp) throw new Error('CoreS3 amplifier unavailable')
  const preparedTransport = preparedTransports.get(requirements)
  if (preparedTransport === null) throw new Error('Prepared audio already consumed')
  if (preparedTransport) preparedTransports.set(requirements, null)
  let device
  let closed = false,
    generation = 0,
    segment,
    settlement,
    closeTask,
    cueAccepted = false,
    fenced = false,
    discarded = false
  let levelTimer
  try {
    if (onLevel) {
      const levels = {}
      levelTimer = Timer.repeat(() => {
        if (closed || signal?.aborted) return
        native('xs_io_audio_levels')(levels)
        onLevel({ direction: 'input', value: levels.micLevel / 32768 })
        onLevel({ direction: 'output', value: levels.outputIdleMs < 100 ? levels.referenceLevel / 32768 : 0 })
      }, 50)
    }
  } catch (error) {
    void preparedTransport?.close()
    throw error
  }
  try {
    amp.sampleRate = 16000
    device = new NativeAudio(preparedTransport)
  } catch (error) {
    if (levelTimer !== undefined) Timer.clear(levelTimer)
    void preparedTransport?.close()
    amp.sampleRate = 24000
    throw error
  }
  const input = Object.freeze({ format: liveAudioRequirements.input[0] })
  function settle(discard) {
    if (closed) return Promise.reject(new Error('Audio lease closed'))
    // RTP is continuous. Its packets carry no conversation output or generation ID.
    // The gate stays shut until the pipeline opens a fresh peer and lease.
    if (discard) discarded = true
    device.fence(discard)
    fenced = true
    if (!settlement)
      settlement = (async () => {
        const end = Date.now() + 1500
        while (!device.quiet()) {
          if (closed || Date.now() >= end) throw new Error('WebRTC playback did not quiesce')
          await new Promise((resolve) => Timer.set(resolve, 10))
        }
        if (!segment) return []
        return [{ ...segment, position: { basis: 'unknown' }, state: discarded ? 'interrupted' : 'played' }]
      })()
    return settlement
  }
  const output = {
    laneCount: 2,
    tryPlayStopCue() {
      if (closed || closeTask || fenced || !segment || !device.stopCue()) return false
      cueAccepted = true
      fenced = true
      discarded = true
      return true
    },
    format: liveAudioRequirements.output[0],
    budget,
    begin(outputId, value) {
      if (fenced || closed || segment || value !== generation) throw new Error('Invalid WebRTC playback generation')
      segment = { outputId, generation }
      return this
    },
    async finish(outputId) {
      if (!segment || segment.outputId !== outputId) throw new Error('Unknown WebRTC output')
      return (await settle(false))[0]
    },
    fence(next) {
      if (next < generation) throw new Error('Stale WebRTC playback generation')
      generation = next
      return settle(true)
    },
  }
  handles.set(input, { native: device, output })
  return {
    input,
    output,
    media: {
      connect() {
        throw new Error('WebRTC PCM endpoints require the native peer')
      },
    },
    async setInputEnabled(enabled) {
      device.setInput(enabled)
    },
    setVolume(gain) {
      device.setVolume(gain)
    },
    close() {
      closeTask ??= Promise.resolve().then(async () => {
        if (levelTimer !== undefined) Timer.clear(levelTimer)
        if (preparedTransport) await preparedTransport.close()
        try {
          // Drain the optional cue after signaling, with room for the 265 ms cue and DMA tail.
          if (cueAccepted) {
            const deadline = Date.now() + 400
            while (Date.now() < deadline && device.cuePending()) await new Promise((resolve) => Timer.set(resolve, 10))
          }
        } finally {
          device.close()
          amp.sampleRate = 24000
          closed = true
          handles.delete(input)
        }
      })
      return closeTask
    },
  }
}
