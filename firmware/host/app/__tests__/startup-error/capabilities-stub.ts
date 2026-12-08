export type Button = {
  subscribe(listener: (event: { pressed: boolean }) => void): () => void
}
export type { StackchanContext } from 'startup-error-ports'
