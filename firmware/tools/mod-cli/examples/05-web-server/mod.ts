import type { HttpListener } from 'capabilities'
import { defineMod, type ModSetup } from 'mod-kit'

const PORT = 8080
const START_KEY = 'api-study-05-http-start'
const STOP_KEY = 'api-study-05-http-stop'

const setup: ModSetup = (context, _options, scope) => {
  let server: HttpListener | undefined

  // This is a deliberately read-only fixture; the listener is not private.
  const prepared = context.connectivity.HttpServer.create({
    port: PORT,
    maxRequestBodyBytes: 0,
    routes: [{ method: 'GET', path: '/status', handle: c => c.json({ device: 'Stack-chan', status: 'ready', readOnly: true }) }],
  })
  if (!prepared.ok) {
    context.ui.showBalloon('HTTP: ' + prepared.error.code)
    return
  }

  const configuration = prepared.value

  function stop() {
    if (!server) return
    const closed = server.close()
    if (!closed.ok) trace(closed.error.message + '\n')
    else server = undefined
  }

  function start() {
    if (server) return
    const opened = configuration.start()
    if (!opened.ok) {
      context.ui.showBalloon(`HTTP: ${opened.error.code}`)
      trace(`[api-study] 05-web-server start failed: ${opened.error.code}\n`)
      return
    }
    server = opened.value
    trace(`[api-study] 05-web-server listening on port ${opened.value.port}\n`)
  }

  const drawer = context.ui.drawer
  scope.own(stop)
  drawer.addDrawerButton({ key: START_KEY, label: 'Start local HTTP', callback: start })
  scope.own(() => drawer.removeDrawerButton(START_KEY))
  drawer.addDrawerButton({ key: STOP_KEY, label: 'Stop local HTTP', callback: stop })
  scope.own(() => drawer.removeDrawerButton(STOP_KEY))
  trace('[api-study] 05-web-server ready; listener is stopped until explicitly started\n')
}

export const { onContextCreated, onClose } = defineMod({ setup })
