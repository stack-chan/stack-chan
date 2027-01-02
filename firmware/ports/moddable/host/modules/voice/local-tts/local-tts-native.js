class NativeLocalTTS @ "xs_local_tts_destructor" {
  constructor() @ "xs_local_tts_constructor"
  start(text, preset, voice, speedPercent) @ "xs_local_tts_start"
  read(buffer) @ "xs_local_tts_read"
  close() @ "xs_local_tts_close"
}
Object.freeze(NativeLocalTTS.prototype)
export default NativeLocalTTS
