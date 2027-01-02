declare module 'local-tts-native' {
  export default class NativeLocalTTS {
    start(text: string, preset: number, voice: number, speedPercent: number): number
    read(buffer: ArrayBuffer): number
    close(): void
  }
}
