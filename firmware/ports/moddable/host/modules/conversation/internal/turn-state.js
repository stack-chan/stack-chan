const advance = native('xs_sc_turn_apply')

export class TurnState {
  #state = new Uint32Array(2)
  get generation() {
    return this.#state[0]
  }
  get phase() {
    return this.#state[1]
  }
  apply(owner, event) {
    return advance(this.#state.buffer, owner, event)
  }
}
