import resample from 'pcm-resampler'
import * as output from 'stopwatch-output'
import { createResampledOutput } from 'stopwatch-resampled-output'
import Time from 'time'
import Timer from 'timer'
import PcmPage, { measureLevel } from 'voice-buffered-pcm-page'
import { createBufferedPlayback } from 'voice-buffered-playback'

function openDriver(sampleRate, volume, limit, onLevel) {
  return output.openOutput(
    sampleRate,
    volume,
    limit,
    onLevel,
    {
      now: () => Time.ticks,
      emit: (values) => trace(`VOICE_SINK ${values.join(' ')}\n`),
      emitSupply: (values) => trace(`VOICE_SUPPLY ${values.join(' ')}\n`),
    },
    {
      setTimer: (callback, ms) => Timer.set(callback, ms),
      clearTimer: (timer) => Timer.clear(timer),
    },
    measureLevel,
  )
}

const resampled = createResampledOutput({
  minimumOutputBytes: 4 * output.minimumOutputBytes,
  resample,
  openOutput: (sampleRate, volume, limit, onLevel) =>
    createBufferedPlayback({
      allocatePage: () => new PcmPage(),
      openOutput: (gain) => openDriver(sampleRate, gain, limit, onLevel),
      streamingLeadBytes: 35 * sampleRate * 2,
      volume,
    }),
})

export const minimumOutputBytes = resampled.minimumOutputBytes
export function openOutput(sampleRate, volume, limit, onLevel) {
  // Live Muse already supplies the codec rate. Keep DMA drain and interruption
  // on the same driver, without staging a whole synthesized response.
  if (sampleRate === 16000) return openDriver(sampleRate, volume, limit, onLevel)
  return resampled.openOutput(sampleRate, volume, limit, onLevel)
}
