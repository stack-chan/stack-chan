import type { ModOperationError } from '../modules/util/mod-operation-error.js'
import type { ConversationPipeline, PipelineOptions, VoiceSignal } from 'stackchan/voice/contracts'
import { createConversationPipeline } from 'stackchan/voice/pipeline'
import { type AsyncResult, err, ok } from 'stackchan-result'

type SessionCommand<K extends 'submit' | 'interrupt' | 'setMicrophoneMuted' | 'close'> = (
  ...args: Parameters<ConversationPipeline[K]>
) => AsyncResult<Awaited<ReturnType<ConversationPipeline[K]>>, ModOperationError>

export type ModConversation = {
  readonly capabilities: ConversationPipeline['capabilities']
  submit: SessionCommand<'submit'>
  interrupt: SessionCommand<'interrupt'>
  setMicrophoneMuted: SessionCommand<'setMicrophoneMuted'>
  close: SessionCommand<'close'>
  [Symbol.asyncDispose](): Promise<void>
}

async function attempt<T>(run: () => Promise<T>): AsyncResult<T, ModOperationError> {
  try {
    return ok(await run())
  } catch (cause) {
    const voiceCode = cause instanceof Error && 'code' in cause ? cause.code : undefined
    const code =
      voiceCode === 'device_busy'
        ? 'audio-busy'
        : voiceCode === 'unsupported_capability'
          ? 'unsupported'
          : 'conversation-failed'
    return err({ code, message: cause instanceof Error ? cause.message : 'Conversation operation failed' })
  }
}

export async function openModConversation(
  options: PipelineOptions,
  owners: Set<() => Promise<void>>,
  isContextClosed: () => boolean,
  signal?: VoiceSignal,
): AsyncResult<ModConversation, ModOperationError> {
  return attempt(async () => {
    let closing = false
    const pipeline = createConversationPipeline(
      {
        ...options,
        onEvent:
          options.onEvent &&
          ((event) => {
            if (closing || isContextClosed()) return
            if (event.type === 'error' && event.fatal) closing = true
            options.onEvent?.(event)
          }),
      },
      () => {
        closing = true
        owners.delete(release)
        signal?.removeEventListener('abort', abortStartup)
      },
    )
    async function release() {
      closing = true
      await pipeline.close({ mode: 'abort' })
    }
    function abortStartup() {
      void release().catch(() => {})
    }
    owners.add(release)
    signal?.addEventListener('abort', abortStartup)
    try {
      if (isContextClosed()) throw new Error('Conversation closed during startup')
      await pipeline.start()
      signal?.removeEventListener('abort', abortStartup)
      if (closing || isContextClosed()) throw new Error('Conversation closed during startup')
    } catch (error) {
      await release().catch(() => {})
      throw error
    }
    const session: ModConversation = {
      capabilities: pipeline.capabilities,
      submit: (...args) => attempt(() => pipeline.submit(...args)),
      interrupt: () => attempt(() => pipeline.interrupt()),
      setMicrophoneMuted: (muted) => attempt(() => pipeline.setMicrophoneMuted(muted)),
      close: (options) => {
        closing = true
        return attempt(() => pipeline.close(options))
      },
      async [Symbol.asyncDispose]() {
        const closed = await this.close()
        if (!closed.ok) throw Object.assign(new Error(closed.error.message), { code: closed.error.code })
      },
    }
    return session
  })
}
