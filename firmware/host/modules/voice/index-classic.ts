import type { getLiveConversation as getLiveConversationType } from './available-conversations.js'
import { createCascadedConversation, createPushToTalk } from 'stackchan/voice/cascaded'
import type { ConversationPipeline as Pipeline, Microphone, Speaker } from 'stackchan/voice/contracts'
import { createConversationPipeline } from 'stackchan/voice/pipeline'
import { createVoiceScope } from 'stackchan/voice/scope'

export type * from 'stackchan/voice/contracts'
export type {
  LiveDecisionEvent,
  LiveOptions,
  LiveTranscriptEventType,
  TranscriptDecisionTrigger,
} from './live-options.js'
export type ConversationPipeline = Pipeline
export const ConversationPipeline = { create: createConversationPipeline }
export const CascadedConversation = { create: createCascadedConversation }
export const PushToTalk = { create: createPushToTalk }
export const VoiceScope = { create: createVoiceScope }
export type { LocalTTS, WakeWordSupport } from './available-conversations.js'

const unavailable = () => undefined

export function getLiveConversation(
  _microphone: Microphone | undefined,
  _speaker: Speaker,
): ReturnType<typeof getLiveConversationType> {
  return undefined
}

export { unavailable as getLocalTTS, unavailable as getWakeWordSupport }
