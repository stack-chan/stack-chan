import Modules from 'modules'
import { startOtaServer } from 'ota-server'

/**
 * Start the host OTA listener when a non-empty update key is provided.
 * Callers in the app layer resolve preference/config values.
 * @param {{ key?: unknown, port?: unknown }} [options]
 */
export function startHostOtaService(options = {}) {
  if (!Modules.has('embedded:update')) return undefined
  const key = typeof options.key === 'string' ? options.key.trim() : ''
  if (!key) {
    trace('[ota] disabled (set preference update.key to enable)\n')
    return undefined
  }
  const port = Number.isSafeInteger(options.port) && options.port > 0 ? options.port : undefined
  try {
    const server = startOtaServer({ key, port })
    trace(`[ota] listening on port ${server.port}\n`)
    return server
  } catch (error) {
    trace(`[ota] failed to start: ${error}\n`)
    return undefined
  }
}
