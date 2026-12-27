import { MuseChatTurn } from 'chat-turn'

function error(code = 'provider_failed') {
  return Object.assign(new Error('Muse chat operation failed'), { code })
}

export class MuseChatSession {
  constructor(options, dependencies) {
    if (
      typeof options.nodeId !== 'string' ||
      typeof options.sessionId !== 'string' ||
      !/^[a-zA-Z0-9_-]{1,128}$/.test(options.nodeId) ||
      !/^[a-zA-Z0-9_-]{1,128}$/.test(options.sessionId)
    )
      throw error('unsupported_capability')
    this.options = { ...options }
    this.dependencies = dependencies
    this.state = 'closed'
    this.generation = 0
    this.timers = []
    this.retired = []
  }

  timer(callback, milliseconds) {
    const generation = this.generation
    const timer = this.dependencies.setTimer(() => {
      this.timers = this.timers.filter((value) => value !== timer)
      if (generation !== this.generation) return
      try {
        callback()
      } catch (cause) {
        this.fail(cause?.code)
      }
    }, milliseconds)
    this.timers.push(timer)
    return timer
  }

  clear(timer) {
    this.dependencies.clearTimer(timer)
    this.timers = this.timers.filter((value) => value !== timer)
  }

  connect() {
    if (this.poisoned) return Promise.reject(error('cancelled_unconfirmed'))
    if (this.state !== 'closed') return Promise.reject(error('device_busy'))
    this.state = 'connecting'
    this.nextStream = 3
    this.generation++
    const generation = this.generation
    return new Promise((resolve, reject) => {
      this.opening = { resolve, reject }
      this.connectionTimer = this.timer(() => this.fail('deadline_exceeded'), 20000)
      try {
        this.transport = this.dependencies.open(this.options, (type, data) => {
          if (generation !== this.generation) return
          try {
            this.event(type, data)
          } catch (cause) {
            if (type === 1) this.dependencies.onDiagnostic?.('note_connect_start_failed')
            if (type === 2 && this.state === 'handshake')
              this.dependencies.onDiagnostic?.('note_connect_handshake_failed')
            this.fail(cause?.code)
          }
        })
      } catch (cause) {
        const reason =
          [
            'Muse account transport configuration',
            'Muse account transport allocation',
            'Muse account Noise initialization',
            'Muse account WebSocket initialization',
            'Muse account WebSocket events',
            'Muse account WebSocket start',
            'Muse account transport unavailable',
          ].indexOf(cause?.message) + 1
        this.dependencies.onDiagnostic?.(`note_connect_open_${reason}`)
        this.fail()
      }
    })
  }

  allocate() {
    if (this.nextStream > 0x7ffffffd) throw error('resource_exhausted')
    const stream = this.nextStream
    this.nextStream += 2
    return stream
  }

  event(type, data) {
    if (type === 3) {
      this.dependencies.onDiagnostic?.('note_transport_closed')
      const reason = new Uint8Array(data ?? new ArrayBuffer(0))
      if (reason.length === 1 && reason[0] <= 23) this.dependencies.onDiagnostic?.(`note_transport_reason_${reason[0]}`)
      throw error()
    }
    if (type === 1) {
      if (this.state !== 'connecting') throw error()
      this.transport.start()
      this.state = 'handshake'
      return
    }
    if (type !== 2) throw error()
    if (this.state === 'handshake') {
      this.transport.handshake(data)
      this.clear(this.connectionTimer)
      this.state = 'ready'
      const opening = this.opening
      this.opening = undefined
      opening.resolve()
      return
    }
    const frame = this.transport.receive(data)
    if (!frame) return
    if (frame.kind === 2 && Number.isInteger(frame.status))
      this.dependencies.onDiagnostic?.(`note_http_${frame.status}`)
    if (frame.kind === 4) {
      this.dependencies.onDiagnostic?.('note_reset_received')
      if (frame.stream === this.pending?.subscription || frame.stream === this.pending?.request) throw error()
      return
    }
    const pending = this.pending
    if (!pending) return
    if (frame.stream === pending.subscription) {
      if (frame.kind === 2) {
        if (frame.status === 404 && !pending.sent) {
          pending.fresh = true
          pending.subscription = undefined
          this.post()
          return
        }
        if (frame.status < 200 || frame.status >= 300) throw error()
        if (!pending.sent) this.post()
      }
      this.feedLines(frame.body)
      if (frame.end) {
        this.dependencies.onDiagnostic?.('note_subscription_end')
        throw error()
      }
    } else if (frame.stream === pending.request) {
      if (frame.kind === 2 && (frame.status < 200 || frame.status >= 300)) throw error()
      for (const byte of new Uint8Array(frame.body ?? new ArrayBuffer(0))) {
        if (pending.ack.length >= 8192) throw error('resource_exhausted')
        pending.ack.push(byte)
      }
      if (frame.end) {
        const acknowledgement = JSON.parse(this.dependencies.decode(Uint8Array.from(pending.ack).buffer))
        if (acknowledgement.error || acknowledgement.ok === false) throw error()
        this.dependencies.onDiagnostic?.('note_ack_received')
        pending.turn.acknowledge(acknowledgement, this.dependencies.now())
        pending.request = undefined
        if (pending.fresh) this.subscribe()
      }
    }
  }

  subscribe() {
    this.pending.line ??= new Uint8Array(4096)
    this.pending.lineLength = 0
    this.pending.subscription = this.allocate()
    this.transport.request(
      this.pending.subscription,
      2,
      this.dependencies.encode(JSON.stringify({ session_id: this.options.sessionId })),
    )
  }

  post() {
    const pending = this.pending
    this.dependencies.onDiagnostic?.('note_post_begin')
    pending.sent = true
    pending.request = this.allocate()
    this.transport.request(pending.request, 1, pending.body)
  }

  feedLines(body) {
    const pending = this.pending
    if (body?.byteLength && !pending.sawBody) {
      pending.sawBody = true
      this.dependencies.onDiagnostic?.('note_subscription_body')
    }
    for (const byte of new Uint8Array(body ?? new ArrayBuffer(0))) {
      if (byte !== 10) {
        if (pending.lineLength === pending.line.length) {
          if (pending.lineLength >= 262144) throw error('resource_exhausted')
          const line = new Uint8Array(pending.lineLength * 2)
          line.set(pending.line)
          pending.line = line
        }
        pending.line[pending.lineLength++] = byte
      } else if (pending.lineLength) {
        pending.turn.feed(
          JSON.parse(this.dependencies.decode(pending.line.slice(0, pending.lineLength).buffer)),
          this.dependencies.now(),
        )
        if (pending.turn.replies.length && !pending.sawReply) {
          pending.sawReply = true
          this.dependencies.onDiagnostic?.('note_reply_event')
        }
        pending.line.fill(0, 0, pending.lineLength)
        pending.lineLength = 0
      }
    }
  }

  send({ message }, { signal } = {}) {
    if (this.state !== 'ready' || this.pending) return Promise.reject(error('device_busy'))
    if (signal?.aborted) return Promise.reject(error('cancelled'))
    if (typeof message !== 'string' || !message.trim()) return Promise.reject(error('unsupported_capability'))
    const body = this.dependencies.encode(
      JSON.stringify({
        message,
        session_id: this.options.sessionId,
        output_modality: 'text',
        device_id: this.options.nodeId,
        device: 'mcu-wearable',
      }),
    )
    if (body.byteLength > 4096) return Promise.reject(error('resource_exhausted'))
    return new Promise((resolve, reject) => {
      const abort = () => this.fail('cancelled_unconfirmed')
      const turn = new MuseChatTurn(this.options.sessionId, this.retired)
      this.pending = { body, resolve, reject, signal, abort, turn, ack: [] }
      signal?.addEventListener('abort', abort)
      const started = this.dependencies.now()
      const check = () => {
        const pending = this.pending
        if (!pending) return
        const now = this.dependencies.now()
        if (pending.turn.complete(now)) {
          this.dependencies.onDiagnostic?.('note_reply_complete')
          this.transport.resetStream(pending.subscription)
          signal?.removeEventListener('abort', abort)
          this.pending = undefined
          this.retired.push(...turn.observed, ...turn.userIds)
          if (this.retired.length > 2048) {
            reject(error('resource_exhausted'))
            this.close()
            return
          }
          resolve(turn.result())
        } else if (now - started >= (this.options.turnTimeoutMs ?? 120000)) this.fail('deadline_exceeded')
        else this.timer(check, 200)
      }
      try {
        this.subscribe()
        this.timer(check, 200)
      } catch {
        this.fail()
      }
    })
  }

  fail(code = 'provider_failed') {
    this.close(
      ['cancelled', 'cancelled_unconfirmed', 'deadline_exceeded', 'resource_exhausted'].includes(code)
        ? code
        : 'provider_failed',
    )
  }

  close(code = 'cancelled_unconfirmed') {
    this.generation++
    this.state = 'closed'
    const transport = this.transport
    this.transport = undefined
    for (const timer of this.timers) this.dependencies.clearTimer(timer)
    this.timers = []
    this.opening?.reject(error(code))
    this.opening = undefined
    const pending = this.pending
    this.pending = undefined
    if (pending?.sent) this.poisoned = true
    pending?.signal?.removeEventListener('abort', pending.abort)
    pending?.reject(error(code))
    transport?.close()
  }
}
