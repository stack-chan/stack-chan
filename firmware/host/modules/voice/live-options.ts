import type { Delegation } from './contracts.js'

export type Transcript = { role: 'user' | 'assistant'; delta: string; start_ms: number; end_ms: number }
export type LiveTranscriptEventType = 'session.input_transcript.delta' | 'session.output_transcript.delta'

/** Timing and correlation data for Decisions. This callback does not receive transcript text. */
export type LiveDecisionEvent =
  | { type: LiveTranscriptEventType; event_id: string; end_ms: number }
  | {
      type: 'decision.event'
      delegation_id: string | null
      trigger_id: string
      source_event_type: LiveTranscriptEventType
      source_event_id: string
      event: {
        type: 'decision.completed'
        decision: { answers: readonly { type: 'choice'; name: string; choice: string }[] }
      }
    }

export type TranscriptDecisionTrigger = {
  type: 'decisions'
  event_type: LiveTranscriptEventType
  decisions: {
    questions: readonly {
      type: 'choice'
      name: string
      instructions: string
      choices: readonly { value: string }[]
    }[]
  }
}
export type LiveSessionSettings = {
  model?: string
  instructions: string
  audio: { output: { voice: string } }
  delegation?: object
  triggers?: readonly TranscriptDecisionTrigger[]
  store: false
}
export type Signaling = {
  createSession(input: {
    sdp: string
    session: LiveSessionSettings
    canStart(): boolean
    starting(): void
  }): Promise<{ status: number; text(): Promise<string> } | undefined>
  acceptSession?(result: { session: { id: string }; [key: string]: unknown }): void
  hangup(input: { sessionId: string }): Promise<void>
}
type SignaledDelegation = Omit<Extract<Delegation, { kind: 'hosted' }>, 'model'> & { model?: string }
export type LiveOptions = (
  | { apiKey: string; signaling?: never; delegation?: Delegation }
  | { signaling: Signaling; apiKey?: never; delegation?: Delegation | SignaledDelegation }
) & {
  model?: string
  voice?: string
  instructions?: string
  triggers?: readonly TranscriptDecisionTrigger[]
  toolTimeout?: number
  onToolResult?(result: {
    callId: string
    responseId: string
    delegationId: string
    name: string
    output?: string
    error?: string
  }): void
  onStateChanged?(state: 'idle' | 'connecting' | 'connected' | 'closing' | 'closed' | 'error'): void
  onStandbyChanged?(standby: boolean): void
  onTranscript?(fragment: Transcript): void
  onDecisionEvent?(event: LiveDecisionEvent): void
  /** @deprecated Use the Conversation event stream or onDecisionEvent. */
  onEvent?(event: { type: string; [key: string]: unknown }): void
  onError?(error: Error & { code: string; stage: string; status?: number }): void
}
