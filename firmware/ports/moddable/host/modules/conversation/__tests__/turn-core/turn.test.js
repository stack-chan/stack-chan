import { TurnState } from 'stackchan/internal/turn-state'

const turn = new TurnState()
function step(owner, event, accepted, generation, phase) {
  if (turn.apply(owner, event) !== accepted || turn.generation !== generation || turn.phase !== phase)
    throw new Error(`turn owner=${owner} event=${event} -> ${turn.generation}/${turn.phase}`)
}
function speech(id) {
  step(id - 1, 0, true, id, 1)
  step(id, 1, true, id, 2)
  step(id, 2, true, id, 3)
  step(id, 3, true, id, 4)
  step(id, 4, true, id, 5)
  step(id, 5, true, id, 6)
  step(id, 6, true, id, 7)
  step(id, 7, true, id, 8)
}
speech(1)
speech(2)
step(2, 0, true, 3, 1)
step(3, 1, true, 3, 2)
step(3, 8, true, 3, 9)
step(3, 0, true, 4, 1)
step(4, 1, true, 4, 2)
step(3, 2, false, 4, 2)
step(3, 7, false, 4, 2)
step(4, 2, true, 4, 3)
trace('ok\n')
