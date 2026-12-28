declare module 'realtimeConversation' {
  import type { Conversation, VoiceSignal } from 'stackchan/voice/contracts'
  import type { LiveOptions } from 'stackchan/voice/live-options'

  export type * from 'stackchan/voice/live-options'
  export interface PreparedLivePeer {
    readonly sdp: string
    readonly available: boolean
    claim(): boolean
    cancel(): Promise<void>
    create(
      options: LiveOptions,
      activation: { answer: string; waitForSession(): Promise<{ id: string }> },
    ): Conversation
  }
  export const LiveConversation: {
    create(options: LiveOptions): Conversation
    prepare(options?: { signal?: VoiceSignal }): Promise<PreparedLivePeer>
  }
}
