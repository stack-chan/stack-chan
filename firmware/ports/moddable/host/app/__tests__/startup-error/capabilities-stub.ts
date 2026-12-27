import type { ButtonInputEvent } from 'input-event'

export type Button = {
  subscribe(listener: (event: ButtonInputEvent) => void): () => void
}
export type { StackchanContext } from 'startup-error-ports'
