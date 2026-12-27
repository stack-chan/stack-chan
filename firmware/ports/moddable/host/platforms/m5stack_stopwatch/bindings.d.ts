declare module 'pins/audioout-original' {
  export { default, Mixer } from 'pins/audioout'
}

declare module 'sdk-board-provider' {
  const provider: typeof globalThis.device
  export default provider
}
