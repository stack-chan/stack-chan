declare module 'realtimeConversation' {
  import type { Conversation } from 'stackchan/voice/contracts'
  import type { LiveOptions } from 'stackchan/voice/live-options'

  export type * from 'stackchan/voice/live-options'
  export const LiveConversation: { create(options: LiveOptions): Conversation }
}
