export type ModOperationError = Readonly<{
  code:
    | 'context-closed'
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
}>
