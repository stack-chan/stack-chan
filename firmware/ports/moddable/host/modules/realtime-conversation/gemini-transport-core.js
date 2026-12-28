export function createGeminiTransport({ Peer, createVoiceScope, requirements, borrowLiveAudio, uuid }) {
  const media = Object.freeze({ ...requirements, nativeBackend: 'gemini-live-webrtc' })
  return class GeminiTransport {
    #scope = createVoiceScope()
    #opening
    #closing
    #lease
    #audio
    #peer
    #microphone
    #speaker
    #notify
    #volume

    constructor(notify, { microphone, speaker }) {
      if (!microphone?.runtime || microphone.runtime !== speaker?.runtime) throw new Error('Unpaired WebRTC ports')
      this.attemptId = uuid()
      this.#microphone = microphone
      this.#speaker = speaker
      this.#notify = notify
    }

    start() {
      if (this.#closing || this.#opening) throw new Error('Transport is single-use')
      this.#opening = this.#open()
      return this.#opening
    }

    async #open() {
      this.#lease = await this.#microphone.runtime.acquire(this.#microphone, this.#speaker, media, {
        budget: { maxBufferedBytes: 131072, maxBufferedMs: 1000 },
        signal: this.#scope.signal,
      })
      if (this.#closing) return
      const { input, output } = this.#lease
      this.#audio = borrowLiveAudio(input, output)
      this.#audio.setInput(false)
      if (this.#volume !== undefined) this.#lease.setVolume(this.#volume)
      output.begin(this.attemptId, 0)
      this.#peer = new Peer((event) => {
        if (!this.#closing) this.#notify(event.type === 'disconnected' ? { type: 'closed' } : event)
      }, this.#audio)
      this.#peer.start({ gemini: true })
    }

    #current() {
      if (!this.#peer || this.#closing) throw new Error('Transport is not running')
      return this.#peer
    }

    acceptAnswer(sdp) {
      this.#current().acceptAnswer(sdp)
    }
    send(data) {
      this.#current().send(data)
    }
    interrupt() {
      this.#current().interrupt()
    }
    setOutputIdle(value) {
      this.#current().setOutputIdle(value)
    }
    setVolume(gain) {
      this.#volume = gain
      if (!this.#closing) this.#lease?.setVolume(gain)
    }
    setMuted(muted) {
      if (!this.#closing) this.#audio?.setInput(!muted)
    }
    tryPlayStopCue() {
      return !this.#closing && this.#lease?.output.tryPlayStopCue() === true
    }
    get stats() {
      return this.#peer?.stats ?? {}
    }

    close() {
      if (!this.#closing) {
        this.#closing = Promise.resolve().then(async () => {
          await this.#opening?.catch(() => {})
          await this.#peer?.close()
          await this.#lease?.close()
        })
        this.#scope.abort()
        this.#audio?.setInput(false)
      }
      return this.#closing
    }
  }
}
