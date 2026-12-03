import Modules from 'modules'
import type { Conversation, Microphone, Speaker } from 'stackchan/voice/contracts'
import { readSource } from 'stackchan/voice/media'
import { createVoiceScope } from 'stackchan/voice/scope'
import { openLocalWake } from 'stackchan/voice/wake-audio'
import type { LiveOptions } from './live-options.js'
import type {
  createWakeConversation as createWakeConversationType,
  WakeConversationAdapters,
} from './wake-conversation.js'

type LiveProvider = { create(options: LiveOptions): Conversation }
type WakeFactory = typeof createWakeConversationType
type Detector = { start(): void; detect(bytes: Uint8Array): boolean; close(): void | Promise<void> }

export type WakeWordSupport = Readonly<{
  createConversation: WakeFactory
  openDetector: WakeConversationAdapters['openDetector']
}>

/** Returns a Live Conversation factory only on a host with matching audio hardware. */
export function getLiveConversation(microphone: Microphone | undefined, speaker: Speaker): LiveProvider | undefined {
  if (
    !microphone ||
    microphone.runtime !== speaker.runtime ||
    !Modules.has('realtimeConversation') ||
    !(globalThis as { amp?: unknown }).amp
  )
    return
  return (Modules.importNow('realtimeConversation', true) as { LiveConversation: LiveProvider }).LiveConversation
}

/** The detector owns local capture only; the MOD never receives PCM or a native detector. */
export function getWakeWordSupport(microphone: Microphone | undefined, speaker: Speaker): WakeWordSupport | undefined {
  if (
    !microphone ||
    microphone.runtime !== speaker.runtime ||
    !Modules.has('stackchan/voice/wake-conversation') ||
    !Modules.has('wakeword-wakenet')
  )
    return
  const { createWakeConversation } = Modules.importNow('stackchan/voice/wake-conversation', true) as {
    createWakeConversation: WakeFactory
  }
  return {
    createConversation: createWakeConversation,
    openDetector(onWake, scope, onFault) {
      return openLocalWake(
        {
          microphone,
          speaker,
          createScope: createVoiceScope,
          createDetector() {
            const { default: WakeNet } = Modules.importNow('wakeword-wakenet', true) as { default: new () => Detector }
            return new WakeNet()
          },
          readSource,
          onWake,
          onEnd: onFault,
        },
        scope,
      )
    },
  }
}
