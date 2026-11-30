declare module 'stackchan/internal/turn-state' {
  export class TurnState {
    readonly generation: number
    readonly phase: number
    apply(owner: number, event: number): boolean
  }
}
