import type { HttpListener } from 'capabilities'
import { defineMod, type ModSetup } from 'mod-kit'

const PORT = 8080
const START_KEY = 'api-study-05-http-start'
const STOP_KEY = 'api-study-05-http-stop'

const setup: ModSetup = (context, _options, scope) => {
  let server: HttpListener | undefined

  function stop() {
    const current = server
    server = undefined
    current?.close()
  }

  function start() {
    if (server) return
    // This is a deliberately read-only fixture; the listener is not private.
    const opened = context.connectivity.listenHttp({ port: PORT, maxRequestBodyBytes: 0 })
    if (!opened.ok) {
      context.ui.showBalloon(`HTTP: ${opened.error.code}`)
      trace(`[api-study] 05-web-server start failed: ${opened.error.code}\n`)
      return
    }
    server = opened.value
    server.get('/status', c => c.json({ device: 'Stack-chan', status: 'ready', readOnly: true }))
    trace(`[api-study] 05-web-server listening on port ${server.port}\n`)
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
