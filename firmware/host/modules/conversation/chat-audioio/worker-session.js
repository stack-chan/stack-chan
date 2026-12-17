export function startWorkerSession(self, Model, configuration) {
  const pending = []
  const decodingCancelled = new Error('Chat worker closing')
  let requested = 0,
    written = 0,
    socket,
    parser,
    stopped = false
  function fail(message) {
    if (!stopped) self.postMessage({ id: 'failed', string: message })
    stopped = true
  }
  function release() {
    while (pending.length && pending[0].through <= written) {
      const slot = pending.shift().slot
      trace(`[ws] t=${Date.now()} audioConsumed slot=${slot} written=${written} requested=${requested}\n`)
      self.postMessage({ id: 'audioConsumed', slot })
    }
  }
  class WorkerModel extends Model {
    onBase64(offset, size) {
      trace(`[ws] t=${Date.now()} rxAudio offset=${offset} size=${size}\n`)
      super.onBase64(offset, size)
    }
    get ws() {
      return socket
    }
    set ws(value) {
      socket = value && {
        read: (count) => value.read(count),
        close: () => value.close(),
        write(data, options) {
          const credit = value.write(data, options)
          written += data.byteLength
          trace(`[ws] t=${Date.now()} socket write bytes=${data.byteLength} written=${written} credit=${credit}\n`)
          release()
          return credit
        },
      }
    }
    write(data, options) {
      if (stopped) return
      if (requested - written + data.byteLength > 65536) return fail('Chat network queue exceeded 64 KiB')
      trace(`[ws] t=${Date.now()} write bytes=${data.byteLength} requested=${requested} written=${written}\n`)
      requested += data.byteLength
      super.write(data, options)
    }
    read(data, options) {
      if (parser?.barrier && Atomics.load(parser.barrier, 1)) return
      trace(`[ws] t=${Date.now()} read bytes=${data?.byteLength ?? data?.length ?? -1} more=${!!options?.more}\n`)
      try {
        super.read(data, options)
      } catch (error) {
        if (error !== decodingCancelled) throw error
      }
    }
    get parser() {
      return parser
    }
    set parser(value) {
      parser = value
      if (!value) return
      // The SDK parser uses a power-of-two PCM ring and its own blocking wait.
      // A second atomic word lets the owning VM release that wait on shutdown.
      Object.defineProperty(value, 'wait', {
        value: function (head, size, space) {
          if (space >= size) {
            fail('Chat packet exceeds PCM ring')
            throw new RangeError('Audio packet too large')
          }
          const deadline = Date.now() + 5000
          let waited = false
          for (;;) {
            if (Atomics.load(this.barrier, 1)) throw decodingCancelled
            const tail = Atomics.load(this.barrier, 0)
            if (((tail - (head + 1)) & (size - 1)) >= space) {
              if (waited) trace(`[ws] t=${Date.now()} waitDone head=${head} space=${space} tail=${tail}\n`)
              return
            }
            if (!waited) {
              waited = true
              trace(`[ws] t=${Date.now()} wait head=${head} size=${size} space=${space} tail=${tail}\n`)
            }
            if (Date.now() >= deadline) {
              fail('Chat playback deadline exceeded')
              throw new Error('Audio output stalled')
            }
            Atomics.wait(this.barrier, 0, tail, 100)
          }
        },
      })
    }
  }
  new WorkerModel({ inputSampleRate: configuration.inputRate, outputSampleRate: configuration.outputRate })
  const dispatch = self.onmessage
  self.onmessage = (message) => {
    if (stopped) return
    try {
      const before = requested
      dispatch(message)
      // Deepgram can queue a view into the shared input buffer. Keep its slot
      // borrowed until the actual socket has accepted every byte for this packet.
      if (message.id === 'sendAudio') {
        pending.push({ through: requested, slot: message.slot })
        trace(
          `[ws] t=${Date.now()} sendAudio slot=${message.slot} size=${message.size} delta=${requested - before} requested=${requested} written=${written} pending=${pending.length}\n`,
        )
        release()
      }
    } catch (error) {
      fail(String(error))
    }
  }
  self.onmessage(configuration)
}
