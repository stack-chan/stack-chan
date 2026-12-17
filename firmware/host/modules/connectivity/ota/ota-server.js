import flash from 'embedded:storage/flash'
import System from 'embedded:system'
import OTA from 'embedded:update'
import { extractOtaKey, keysMatch } from 'ota-auth'
import Timer from 'timer'

export { extractOtaKey, keysMatch } from 'ota-auth'

const DEFAULT_PORT = 8070
const RESTART_DELAY_MS = 1500

/**
 * Open a streaming HTTP listener that accepts PUT/POST `/ota` firmware bodies.
 * The host HttpServerService buffers whole requests, so OTA needs its own server.
 * @param {{ key: string, port?: number }} options
 */
export function startOtaServer(options) {
  const key = typeof options?.key === 'string' ? options.key.trim() : ''
  if (!key) throw new Error('OTA key required')
  const port = Number.isSafeInteger(options.port) && options.port > 0 ? options.port : DEFAULT_PORT
  const router = new Map()

  const server = new device.network.http.server.io({
    ...device.network.http.server,
    port,
    onRoute(request) {
      const raw = typeof request.path === 'string' ? request.path : ''
      const path = raw.split('?', 1)[0]
      return router.get(path)
    },
  })

  router.set('/ota', {
    onRequest(request) {
      this.status = 200
      this.updater = undefined
      const method = request.method
      if (method !== 'PUT' && method !== 'POST') {
        this.status = 405
        return
      }
      if (!keysMatch(key, extractOtaKey(request) ?? '')) {
        this.status = 401
        return
      }
      try {
        const lengthHeader = request.headers.get('content-length')
        const byteLength = lengthHeader ? Number.parseInt(lengthHeader, 10) : undefined
        const openOptions = { partition: flash.open({ path: 'nextota' }) }
        if (Number.isFinite(byteLength) && byteLength > 0) openOptions.byteLength = byteLength
        this.bytesReceived = 0
        this.updater = OTA.open(openOptions)
      } catch {
        this.status = 500
      }
    },
    onReadable(_count) {
      if (this.status !== 200 || !this.updater) {
        try {
          this.read()
        } catch {
          // Drop rejected payload bytes.
        }
        return
      }
      try {
        const bytes = this.read()
        this.bytesReceived += bytes.byteLength
        this.updater.write(bytes)
      } catch {
        this.status = 500
        try {
          this.updater?.close()
        } catch {
          // Already aborted.
        }
        this.updater = undefined
      }
    },
    onResponse(response) {
      try {
        if (this.status === 200 && this.updater) {
          this.updater.complete()
          Timer.set(() => System.restart?.(), RESTART_DELAY_MS)
        }
      } catch {
        this.status = 500
      } finally {
        try {
          this.updater?.close()
        } catch {
          // Ignore double-close.
        }
        this.updater = undefined
      }
      response.status = this.status
      response.headers.set('content-length', 0)
      this.respond(response)
    },
    onError() {
      try {
        this.updater?.close()
      } catch {
        // Ignore.
      }
      this.updater = undefined
    },
  })

  return {
    port: server.port,
    close() {
      server.close()
    },
  }
}
