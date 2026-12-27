const pageBytes = 16 * 1024
const writeBytes = 4092
const maxQueuedBytes = 4 * 1024 * 1024

function cancelled() {
  return Object.assign(new Error('audio closed'), { code: 'cancelled' })
}

export function createBufferedPlayback({ allocatePage, openOutput, volume, streamingLeadBytes }) {
  const pages = []
  // Offsets are relative to the first live page, not the start of the message.
  let length = 0
  let submittedFrames = 0
  let closed = false
  let sealed = false
  let streaming = streamingLeadBytes === undefined ? 'disabled' : 'waiting'
  let output, playback, resumePlayback, resumeWriter, playbackError

  function releasePages() {
    for (const page of pages) page.close()
    pages.length = 0
  }

  function wakePlayback() {
    const resume = resumePlayback
    resumePlayback = undefined
    resume?.()
  }

  function wakeWriter() {
    const resume = resumeWriter
    resumeWriter = undefined
    resume?.()
  }

  function close() {
    if (closed) return
    closed = true
    wakeWriter()
    wakePlayback()
    try {
      output?.close()
    } finally {
      releasePages()
    }
  }

  async function play() {
    let scratch,
      deferredToDrain = false
    try {
      if (closed) throw cancelled()
      if (!length) throw new Error('empty playback buffer')
      scratch = new Uint8Array(writeBytes)
      let opened
      try {
        opened = openOutput(volume)
      } catch (error) {
        if (sealed || closed) throw error
        deferredToDrain = true
        streaming = 'disabled'
        playback = undefined
        return
      }
      if (closed) {
        opened.close()
        throw cancelled()
      }
      output = opened
      let offset = 0
      while (!closed) {
        if (offset === length) {
          if (sealed) break
          await new Promise((resolve) => {
            resumePlayback = resolve
          })
          continue
        }
        const size = Math.min(writeBytes, pageBytes - offset, length - offset)
        pages[0].get(scratch, 0, offset, size)
        await output.write(scratch.subarray(0, size))
        if (closed) throw cancelled()
        submittedFrames += size / 2
        offset += size
        if (offset === pageBytes || offset === length) {
          pages.shift().close()
          length -= offset
          offset = 0
          wakeWriter()
        }
      }
      if (closed) throw cancelled()
      await output.drain()
      if (closed) throw cancelled()
    } catch (error) {
      playbackError = error
      throw error
    } finally {
      scratch?.fill(0)
      wakeWriter()
      if (!deferredToDrain) releasePages()
    }
  }

  function startPlayback() {
    if (!playback) {
      playback = Promise.resolve().then(play)
      if (!sealed) playback.catch(() => {})
    }
    return playback
  }

  function write(bytes) {
    if (closed || sealed) throw cancelled()
    if (playbackError) throw playbackError
    if (bytes.byteLength > maxQueuedBytes - length && bytes.byteLength <= maxQueuedBytes && length) {
      // A slow speaker should throttle synthesis, not discard a long reply.
      if (!playback && streaming !== 'disabled') startPlayback()
      if (playback) {
        if (resumeWriter) throw new Error('write still pending')
        return new Promise((resolve) => {
          resumeWriter = resolve
        }).then(() => write(bytes))
      }
    }
    try {
      if (bytes.byteLength > maxQueuedBytes - length) throw new Error('PCM buffer limit exceeded')
      for (let offset = 0; offset < bytes.byteLength; ) {
        const index = Math.floor(length / pageBytes)
        const pageOffset = length % pageBytes
        const size = Math.min(bytes.byteLength - offset, pageBytes - pageOffset)
        pages[index] ??= allocatePage()
        pages[index].put(bytes, offset, pageOffset, size)
        length += size
        offset += size
      }
    } catch (error) {
      close()
      throw Object.assign(error, { code: 'resource_exhausted' })
    }
    if (bytes.byteLength && streaming === 'enabled' && length >= streamingLeadBytes) startPlayback()
    wakePlayback()
  }

  return {
    get submittedFrames() {
      return output?.renderedFrames ?? submittedFrames
    },
    setVolume(gain) {
      if (closed) throw cancelled()
      volume = Math.max(0, Math.min(1, gain))
      output?.setVolume(volume)
    },
    allowStreaming() {
      if (streaming === 'waiting') streaming = 'enabled'
    },
    write,
    drain() {
      sealed = true
      wakePlayback()
      return startPlayback()
    },
    close,
  }
}
