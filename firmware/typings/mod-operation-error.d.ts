export type ModOperationError = Readonly<{
  code:
    | 'context-closed'
    | 'camera-busy'
    | 'camera-failed'
    | 'audio-busy'
    | 'audio-failed'
    | 'motion-failed'
    | 'conversation-failed'
    | 'lifecycle-failed'
    | 'connectivity-failed'
    | 'unsupported'
    | 'http-invalid-options'
    | 'http-listen-failed'
  message: string
  protocol?: string
  timeoutMs?: number
}>
