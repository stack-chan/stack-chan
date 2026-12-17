export const DOMAIN = {
  wifi: 'wifi',
  driver: 'driver',
  ui: 'ui',
  tts: 'tts',
  ai: 'ai',
  led: 'led',
  mcp: 'mcp',
  time: 'time',
  update: 'update',
} as const

export const PREF_KEYS: readonly [keyof typeof DOMAIN, string, StringConstructor | NumberConstructor][] = Object.freeze(
  [
    [DOMAIN.wifi, 'ssid', String],
    [DOMAIN.wifi, 'password', String],
    [DOMAIN.ui, 'type', String],
    [DOMAIN.ui, 'language', String],
    [DOMAIN.driver, 'type', String],
    [DOMAIN.driver, 'baudrate', Number],
    [DOMAIN.driver, 'offsetPan', Number],
    [DOMAIN.driver, 'offsetTilt', Number],
    [DOMAIN.tts, 'type', String],
    [DOMAIN.tts, 'host', String],
    [DOMAIN.tts, 'port', Number],
    [DOMAIN.tts, 'token', String],
    [DOMAIN.tts, 'volume', Number],
    [DOMAIN.tts, 'voice', String],
    [DOMAIN.tts, 'speed', Number],
    [DOMAIN.ai, 'token', String],
    [DOMAIN.ai, 'context', String],
    [DOMAIN.mcp, 'token', String],
    [DOMAIN.time, 'timezone', String],
    [DOMAIN.update, 'key', String],
    [DOMAIN.update, 'port', Number],
  ],
  true,
)

export const DEFAULT_FONT = 'OpenSans-Regular-24.bf4'
