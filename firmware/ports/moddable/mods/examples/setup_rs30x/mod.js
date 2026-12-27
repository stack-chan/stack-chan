const buttonSubscriptions = []
function onClose() {
  for (const unsubscribe of buttonSubscriptions.splice(0)) unsubscribe()
}

function onContextCreated(robot) {
  let isRight = false
  buttonSubscriptions.push(
    robot.input.button.a.subscribe((event) => {
      if (!event.pressed) {
        return
      }
      const angle = isRight ? 10 : -10
      trace(`changing angle to ${angle}\n`)
      robot._driver._pan.setAngleInTime(angle, 0.3)
      isRight = !isRight
    }),
  )
}

export default {
  onContextCreated,
  onClose,
}
