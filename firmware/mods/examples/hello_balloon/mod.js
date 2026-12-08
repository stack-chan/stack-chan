export function onContextCreated(context) {
  context.ui.showBalloon('Hello from a MOD!')
  trace('[hello_balloon] balloon shown\n')
}
