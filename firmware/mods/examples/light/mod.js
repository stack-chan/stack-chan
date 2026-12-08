const buttonSubscriptions = []
export function onClose() {
  for (const unsubscribe of buttonSubscriptions.splice(0)) unsubscribe()
}

export function onContextCreated(robot) {
  const led = robot.lighting.led
  if (!led?.a) {
    throw new Error('This device does not support LED or setup LED named as "a".')
  }

  const colors = [
    { r: 255, g: 0, b: 0 },
    { r: 0, g: 255, b: 0 },
    { r: 0, g: 0, b: 255 },
  ]
  buttonSubscriptions.push(
    robot.input.button.a.subscribe((event) => {
      if (event.pressed) {
        const firstColor = colors.shift()
        colors.push(firstColor)
        robot.lighting.lightOn('a', firstColor.r, firstColor.g, firstColor.b)
      }
    }),
  )

  buttonSubscriptions.push(
    robot.input.button.b.subscribe((event) => {
      if (event.pressed) {
        robot.lighting.lightOff('a')
      }
    }),
  )

  buttonSubscriptions.push(
    robot.input.button.c.subscribe((event) => {
      if (event.pressed) {
        robot.lighting.lightRainbow('a')
      }
    }),
  )
}
