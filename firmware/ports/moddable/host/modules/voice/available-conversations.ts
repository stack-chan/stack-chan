import Modules from 'modules'
import type { Conversation, Microphone, Speaker, TTS } from 'stackchan/voice/contracts'
import type { LiveOptions } from './live-options.js'
import type {
  createWakeConversation as createWakeConversationType,
  WakeConversationAdapters,
} from './wake-conversation.js'

type LiveProvider = { create(options: LiveOptions): Conversation }
type WakeFactory = typeof createWakeConversationType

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
    !Modules.has('stackchan/voice/wake-provider') ||
    !Modules.has('wakeword-wakenet')
  )
    return
  const { createWakeWordSupport } = Modules.importNow('stackchan/voice/wake-provider', true) as {
    createWakeWordSupport(microphone: Microphone, speaker: Speaker): WakeWordSupport
  }
  return createWakeWordSupport(microphone, speaker)
}

/** Prefer the local Sano voice and fall back to the built-in Stackchan voice on supported hosts. */
export type LocalTTS = Readonly<{ kind: 'sanotts' | 'stackchan-voice' | 'kome-min' | 'kome' | 'mame'; tts: TTS }>

export function getLocalTTS(preset?: 'kome-min' | 'kome' | 'mame'): LocalTTS | undefined {
  if (preset && Modules.has('stackchan/voice/local-model-tts')) {
    const { createLocalModelTTS } = Modules.importNow('stackchan/voice/local-model-tts', true) as {
      createLocalModelTTS(preset: 'kome-min' | 'kome' | 'mame', voice: number): TTS
    }
    return { kind: preset, tts: createLocalModelTTS(preset, preset === 'mame' ? 1 : 0) }
  }
  if (Modules.has('stackchan/voice/sanotts')) {
    const { createSanoTTS } = Modules.importNow('stackchan/voice/sanotts', true) as { createSanoTTS(): TTS }
    return { kind: 'sanotts', tts: createSanoTTS() }
  }
  if (Modules.has('stackchan/voice/stackchan-voice')) {
    const { createStackchanVoiceTTS } = Modules.importNow('stackchan/voice/stackchan-voice', true) as {
      createStackchanVoiceTTS(): TTS
    }
    return { kind: 'stackchan-voice', tts: createStackchanVoiceTTS() }
  }
}
