export type ChatStatusBarState = number
export const ChatStatusBarState: Readonly<
  Record<
    'FAILED' | 'DISCONNECTED' | 'CONNECTING' | 'CONNECTED' | 'SPEAKING' | 'LISTENING' | 'WAITING',
    ChatStatusBarState
  >
>
