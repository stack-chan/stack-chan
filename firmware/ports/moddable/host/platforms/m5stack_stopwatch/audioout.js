import AudioOut from 'embedded:io/audio/out'
import { Mixer } from 'pins/audioout-original'

export { Mixer }

// Only the board's ECMA-419 driver supplies the codec clock and switches the amplifier.
export default class StopWatchAudioOut extends Mixer {
  #output
  #running = false

  constructor(options) {
    super(options)
    try {
      const channels = this.numChannels
      const bitsPerSample = this.bitsPerSample
      if ((channels !== 1 && channels !== 2) || bitsPerSample !== 16) throw new RangeError('Unsupported PCM format')
      const frameBytes = channels * 2
      this.#output = new AudioOut({
        sampleRate: this.sampleRate,
        channels,
        bitsPerSample,
        onWritable: (bytes) => {
          const frames = Math.floor(bytes / frameBytes)
          if (!frames || !this.#running) return
          const pcm = this.mix(frames)
          // Mixer callbacks may stop or close the output during mix().
          if (this.#running) this.#output.write(pcm)
        },
      })
    } catch (error) {
      super.close()
      throw error
    }
  }

  start() {
    if (!this.#output || this.#running) return
    this.#running = true
    try {
      this.#output.start()
    } catch (error) {
      this.#running = false
      throw error
    }
  }

  stop() {
    if (!this.#running) return
    this.#running = false
    this.#output.stop()
  }

  close() {
    const output = this.#output
    if (!output) return
    this.#output = undefined
    this.#running = false
    try {
      output.close()
    } finally {
      super.close()
    }
  }
}
