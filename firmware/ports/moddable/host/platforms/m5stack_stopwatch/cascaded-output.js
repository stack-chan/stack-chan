import resample from 'pcm-resampler'
import * as output from 'stopwatch-output'
import { createResampledOutput } from 'stopwatch-resampled-output'
import Time from 'time'
import Timer from 'timer'
import PcmPage from 'voice-buffered-pcm-page'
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
  )
}

export const { minimumOutputBytes, openOutput } = createResampledOutput({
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
