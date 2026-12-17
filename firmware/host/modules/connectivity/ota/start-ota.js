import loadPreferences from 'loadPreference'
import Modules from 'modules'
import config from 'mc/config'
import { startOtaServer } from 'ota-server'

/**
 * Start the host OTA listener when a non-empty update key is configured.
 * Returns undefined when OTA is unavailable or disabled.
 */
export function startHostOtaService() {
  if (!Modules.has('embedded:update')) return undefined
  const preferences = loadPreferences('update')
  const key =
    typeof preferences.key === 'string' && preferences.key.trim()
      ? preferences.key.trim()
      : typeof config.update?.key === 'string'
        ? config.update.key.trim()
        : ''
  if (!key) {
    trace('[ota] disabled (set preference update.key to enable)\n')
    return undefined
  }
  const port =
    Number.isSafeInteger(preferences.port) && preferences.port > 0
      ? preferences.port
      : Number.isSafeInteger(config.update?.port) && config.update.port > 0
        ? config.update.port
        : undefined
  try {
    const server = startOtaServer({ key, port })
    trace(`[ota] listening on port ${server.port}\n`)
    return server
  } catch (error) {
    trace(`[ota] failed to start: ${error}\n`)
    return undefined
  }
}
