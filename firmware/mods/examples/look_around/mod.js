import { randomBetween } from 'stackchan-util'
import Timer from 'timer'

const buttonSubscriptions = []
export function onClose() {
  for (const unsubscribe of buttonSubscriptions.splice(0)) unsubscribe()
}

export function onContextCreated(robot) {
  let isFollowing = false
  buttonSubscriptions.push(
    robot.input.button.a.subscribe((event) => {
      if (event.pressed) {
        trace('pressed A\n')
        isFollowing = !isFollowing
      }
    }),
  )
  buttonSubscriptions.push(
    robot.input.button.b.subscribe((event) => {
      if (event.pressed) {
        trace('pressed B\n')
      }
    }),
  )
  buttonSubscriptions.push(
    robot.input.button.c.subscribe((event) => {
      if (event.pressed) {
        trace('pressed C\n')
      }
    }),
  )
  const targetLoop = () => {
    if (!isFollowing) {
      robot.motion.lookAway()
      return
    }
    const x = randomBetween(0.4, 1.0)
    const y = randomBetween(-0.4, 0.4)
    const z = randomBetween(-0.02, 0.2)
    trace(`looking at: [${x}, ${y}, ${z}]\n`)
    robot.motion.lookAt([x, y, z])
  }
  Timer.repeat(targetLoop, 5000)
}
