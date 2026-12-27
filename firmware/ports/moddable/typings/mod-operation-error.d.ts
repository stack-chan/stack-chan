type OtherOperationCode =
    | 'context-closed'
    | 'camera-busy'
    | 'camera-failed'
    | 'audio-busy'
    | 'audio-failed'
    | 'conversation-failed'
    | 'lifecycle-failed'
    | 'connectivity-failed'
    | 'unsupported'
    | 'http-invalid-options'
    | 'http-listen-failed'

export type ModOperationError = Readonly<
  | { code: OtherOperationCode | 'motion-failed'; message: string; protocol?: never; timeoutMs?: never }
  | { code: 'motion-failed'; message: string; protocol: 'scservo'; timeoutMs: number }
>
