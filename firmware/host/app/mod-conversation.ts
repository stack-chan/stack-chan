import type { ModOperationError } from 'capabilities'
import type { CloseOptions, ConversationPipeline, PipelineOptions } from 'stackchan/voice/contracts'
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
}

async function attempt<T>(run: () => Promise<T>): AsyncResult<T, ModOperationError> {
  try {
    return ok(await run())
  } catch (cause) {
    return err({ code: 'conversation-failed', message: cause instanceof Error ? cause.message : String(cause) })
  }
}

export async function openModConversation(
  options: PipelineOptions,
  owners: Set<() => Promise<void>>,
): AsyncResult<ModConversation, ModOperationError> {
  return attempt(async () => {
    const pipeline = createConversationPipeline(options)
    let closing = false
    function close(args?: CloseOptions) {
      closing = true
      return pipeline.close(args).finally(() => owners.delete(release))
    }
    async function release() {
      await close({ mode: 'abort' })
    }
    owners.add(release)
    try {
      await pipeline.start()
      if (closing) throw new Error('Conversation closed during startup')
    } catch (error) {
      await release().catch(() => {})
      throw error
    }
    return {
      capabilities: pipeline.capabilities,
      submit: (...args) => attempt(() => pipeline.submit(...args)),
      interrupt: () => attempt(() => pipeline.interrupt()),
      setMicrophoneMuted: (muted) => attempt(() => pipeline.setMicrophoneMuted(muted)),
      close: (options) => attempt(() => close(options)),
    }
  })
}
