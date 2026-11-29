import AudioOut from 'pins/audioout'
import Timer from 'timer'

export class RingSpeaker {
  start(owner, milliseconds, onDone) {
    if (this.owner && owner !== this.owner) return false
    this.stop()
    this.owner = owner
    try {
      const audio = this.audio = new AudioOut({ streams: 1, sampleRate: 24000, bitsPerSample: 16 })
      audio.enqueue(0, AudioOut.Volume, 256)
      audio.enqueue(0, AudioOut.Tone, 1500, Math.ceil(milliseconds * audio.sampleRate / 1000))
      audio.start()
      this.timer = Timer.set(() => {
        this.stop()
        onDone?.()
      }, milliseconds)
      return true
    } catch {
      this.stop()
      return false
    }
  }

  stop(owner) {
    if (owner && this.owner !== owner) return
    this.owner = undefined
    if (this.timer !== undefined) Timer.clear(this.timer)
    this.timer = undefined
    this.audio?.close()
    this.audio = undefined
  }
}

