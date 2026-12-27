import { isNormalizedGain } from 'domain-values'
import type {
  CloseOptions,
  CloseResult,
  ConversationPipeline,
  ConversationSession,
  DuplexLease,
  InputMessage,
  PipelineOptions,
  Scope,
} from 'stackchan/voice/contracts'
import { createVoiceScope, requireActive, voiceError } from 'stackchan/voice/scope'
import Timer from 'timer'

export function createConversationPipeline(options: PipelineOptions, onClosed?: () => void): ConversationPipeline {
  const { microphone, speaker, conversation } = options
  let startTask: Promise<void> | undefined
  let startupDeadline: ReturnType<typeof Promise.withResolvers<never>> | undefined
  let started = false
  let closeTask: Promise<CloseResult> | undefined
  let lease: DuplexLease | undefined
  let session: ConversationSession | undefined
  let scope: ReturnType<typeof createVoiceScope>
  let muted = options.microphoneMuted ?? false
  let appliedMute: boolean | undefined
  let volume: number | undefined
  let gate = Promise.resolve()
  const active = () => {
    if (!session || closeTask || scope?.signal.aborted) throw voiceError('cancelled', 'conversation is not active')
    return session
  }
  const close = (args: CloseOptions = { mode: 'abort' }): Promise<CloseResult> => {
    if (closeTask) return closeTask
    const starting = !started
    const drainMs = started && args.mode === 'drain' ? (args.timeoutMs ?? 5000) : 0
    const shutdownTimeoutMs = options.shutdownTimeoutMs ?? 10000 + drainMs
    let timedOut = false
    const cleanup = Promise.resolve().then(async () => {
      for (const type of ['input.level', 'output.level'] as const) {
        try {
          options.onEvent?.({ type, value: 0 })
        } catch {}
      }
      if (starting) scope?.abort()
      await startTask?.catch(() => {})
      const result = await session?.close(starting ? { mode: 'abort' } : args)
      session = undefined
      scope?.abort()
      await gate.catch(() => {})
      // A failed session close can leave a native callback using the port. Keep the lease quarantined.
      await lease?.close()
      lease = undefined
      onClosed?.()
      return result ?? { reason: 'aborted' as const, remoteFinalization: 'not-required' as const }
    })
    let timer: ReturnType<typeof Timer.set>
    // The deadline bounds the caller's wait. Cleanup still owns the lease until the adapter stops.
    const deadline = new Promise<never>((_, reject) => {
      timer = Timer.set(() => {
        timedOut = true
        const error = voiceError('deadline_exceeded', 'conversation cleanup timed out')
        scope?.abort(error)
        startupDeadline?.reject(error)
        reject(error)
      }, shutdownTimeoutMs)
    })
    const completion = cleanup.finally(() => {
      if (timedOut) closeTask = completion
    })
    closeTask = Promise.race([completion, deadline]).finally(() => {
      Timer.clear(timer)
      scope?.dispose()
    })
    return closeTask
  }
  function start(parent?: Scope) {
    if (startTask || closeTask) return Promise.reject(voiceError('device_busy', 'pipeline is single-use'))
    scope = createVoiceScope(parent?.signal)
    startupDeadline = Promise.withResolvers<never>()
    startTask = Promise.resolve().then(async () => {
      requireActive(scope.signal)
      if (!microphone || !speaker || microphone.runtime !== speaker.runtime)
        throw voiceError('unsupported_capability', 'microphone and speaker must share a runtime')
      lease = await microphone.runtime.acquire(microphone, speaker, conversation.audio, {
        budget:
          options.mediaBudget ??
          (conversation.audio?.playback === 'buffered'
            ? { maxBufferedMs: 500, maxBufferedBytes: 49152 }
            : { maxBufferedMs: 250, maxBufferedBytes: 24000 }),
        signal: scope.signal,
        onLevel:
          options.onEvent &&
          ((level) => {
            if (closeTask || scope.signal.aborted) return
            options.onEvent?.({
              type: level.direction === 'input' ? 'input.level' : 'output.level',
              value: muted && level.direction === 'input' ? 0 : level.value,
            })
          }),
      })
      requireActive(scope.signal)
      if (volume !== undefined) lease.setVolume(volume)
      if (muted) await lease.setInputEnabled(false)
      requireActive(scope.signal)
      session = await conversation.open({
        media: { input: lease.input, output: lease.output, media: lease.media },
        history: options.history ?? [],
        signal: scope.signal,
        onEvent(event) {
          try {
            options.onEvent?.(event)
          } finally {
            if (event.type === 'error' && event.fatal) void close({ mode: 'abort' }).catch(() => {})
          }
        },
      })
      requireActive(scope.signal)
      await applyMute(muted)
      requireActive(scope.signal)
      if (closeTask) throw voiceError('cancelled', 'conversation closed during startup')
      started = true
    })
    scope.signal.addEventListener('abort', () => {
      void close({ mode: 'abort' }).catch(() => {})
    })
    return Promise.race([startTask, startupDeadline.promise])
      .catch(async (error) => {
        scope.abort(error)
        await close({ mode: 'abort' })
        throw error
      })
      .finally(() => {
        startupDeadline = undefined
      })
  }
  async function applyMute(next: boolean) {
    const current = session
    const audio = lease
    if (!current || !audio || closeTask) return
    if (appliedMute === next) return
    await audio.setInputEnabled(false)
    appliedMute = true
    if (closeTask) return
    await current.setInputEnabled(!next)
    if (!next && !closeTask) {
      await audio.setInputEnabled(true)
      appliedMute = false
    }
  }
  return {
    capabilities: conversation.capabilities,
    tryPlayStopCue() {
      if (!session || closeTask || scope?.signal.aborted || !lease || (lease.output.laneCount ?? 1) < 2) return false
      return lease.output.tryPlayStopCue?.() ?? false
    },
    start,
    close,
    async submit(message: InputMessage, subScope?: Scope) {
      const caps = conversation.capabilities
      if (
        !caps.inputRoles.includes(message.role) ||
        message.content.some((part) => (part.type === 'input_text' ? !caps.textInput : !caps.imageInput))
      )
        throw voiceError('unsupported_capability', 'message is not supported by this conversation')
      return active().submit(message, subScope ?? scope)
    },
    async interrupt() {
      const result = await active().interrupt()
      if (result.history === 'restart-required') await close({ mode: 'abort' })
      return result
    },
    setVolume(gain: number) {
      if (!isNormalizedGain(gain)) throw new RangeError('volume')
      if (closeTask) throw voiceError('cancelled', 'pipeline is closed')
      volume = gain
      lease?.setVolume(gain)
    },
    setMicrophoneMuted(next: boolean) {
      if (closeTask) return Promise.reject(voiceError('cancelled', 'pipeline is closed'))
      muted = next
      if (!startTask) return Promise.resolve()
      gate = gate
        .catch(() => {})
        .then(async () => {
          await startTask
          if (closeTask) throw voiceError('cancelled', 'pipeline is closing')
          await applyMute(next)
        })
      return gate
    },
  }
}
