import { borrowLiveAudio, liveAudioRequirements } from 'realtimeConversation/audioLease'
import { createGeminiTransport } from 'realtimeConversation/gemini-transport-core'
import Peer from 'realtimeConversation/transport'
import { createVoiceScope } from 'stackchan/voice/scope'

export default createGeminiTransport({
  Peer,
  createVoiceScope,
  requirements: liveAudioRequirements,
  borrowLiveAudio,
  uuid: native('xs_live_transport_uuid'),
})
