import { flashTestState } from 'flash-test-state'
import startModManager from 'mod-manager'
import type { Container as PiuContainer } from 'piu/MC'
import { Application } from 'piu/MC'
import { equal } from 'testing/assert'
import Timer from 'timer'

const press = (button: PiuContainer) => {
  const behavior = button.behavior as {
    onTouchBegan(button: PiuContainer, id: number, x: number, y: number): void
    onTouchEnded(button: PiuContainer): void
  }
  behavior.onTouchBegan(button, 0, 0, 0)
  behavior.onTouchEnded(button)
}

const application = new Application(null, { touchCount: 1 })
let restarts = 0
function confirmArchive(current: boolean) {
  startModManager(application, () => {
    restarts += 1
  })
  const list = application.first as PiuContainer
  const scroller = list.first?.next as PiuContainer
  const first = (scroller.first as PiuContainer).first as PiuContainer
  press(current ? (first.next as PiuContainer) : first)
  press((application.first as PiuContainer).last as PiuContainer)
}

confirmArchive(false)
Timer.set(() => {
  equal(flashTestState.erases, 0, 'legacy archive must not erase the current slot')
  equal(flashTestState.writes, 0, 'legacy archive must not write to the current slot')
  equal(
    flashTestState.storage.every((byte) => byte === 42),
    true,
    'current slot must remain unchanged',
  )
  equal(restarts, 0, 'rejected archive must not restart the host')
  confirmArchive(true)
  Timer.set(() => {
    equal(flashTestState.writes, 1, 'current XSA should be written once')
    equal(restarts, 1, 'verified XSA should restart the host')
    trace('@@STACKCHAN_TEST:PASS@@\n')
  }, 10)
}, 10)
