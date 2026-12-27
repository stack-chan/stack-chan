import Modules from 'modules'
import type { WakeWordSupport } from 'stackchan/voice/available-conversations'
import type { Microphone, Speaker } from 'stackchan/voice/contracts'
import { readSource } from 'stackchan/voice/media'
import { createVoiceScope } from 'stackchan/voice/scope'
import { openLocalWake } from 'stackchan/voice/wake-audio'
import { createWakeConversation } from 'stackchan/voice/wake-conversation'

type Detector = { start(): void; detect(bytes: Uint8Array): boolean; close(): void | Promise<void> }

export function createWakeWordSupport(microphone: Microphone, speaker: Speaker): WakeWordSupport {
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
