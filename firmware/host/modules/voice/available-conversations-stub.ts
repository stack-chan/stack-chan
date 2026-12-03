import type {
  getLiveConversation as getLive,
  getLocalTTS as getLocal,
  getWakeWordSupport as getWake,
} from './available-conversations.js'

export type { LocalTTS, WakeWordSupport } from './available-conversations.js'

export const getLiveConversation: typeof getLive = () => undefined
export const getWakeWordSupport: typeof getWake = () => undefined
export const getLocalTTS: typeof getLocal = () => undefined
