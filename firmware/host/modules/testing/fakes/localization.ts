export const SUPPORTED_LOCALES = Object.freeze(['ja', 'en', 'zh-CN', 'pt-BR'] as const)
export type SupportedLocale = (typeof SUPPORTED_LOCALES)[number]
export const DEFAULT_LOCALE: SupportedLocale = 'ja'
export type LocalizationValue = string | number
export type LocalizationValues = Readonly<Record<string, LocalizationValue>>
export type I18nCapability = Readonly<{
  readonly locale: SupportedLocale
  localize: (key: string, values?: LocalizationValues) => string
}>

const japanese: Readonly<Record<string, string>> = Object.freeze({
  'boot.wifiNotFound': '保存済みWi-Fiが見つかりません',
  'boot.wifiFailed': 'Wi-Fi接続に失敗しました',
  'boot.timeSyncFailed': 'Wi-Fi接続済み: 時刻同期に失敗しました',
  'status.notConnected': '未接続',
  'status.connected': '接続済み',
  'status.connecting': '接続中',
  'status.scanning': 'スキャン中',
  'status.syncingTime': '時刻同期中',
  'status.reconnecting': '再接続中',
  'status.failed': '接続失敗',
  'status.closed': '終了',
  'status.ready': '準備完了',
  'status.off': 'オフ',
  'status.unknown': '不明',
  'language.portugueseBrazil': 'Português (Brasil)',
  'drawer.face.cat': 'ねこ',
  'drawer.speak': '話す',
  'balloon.hello': 'スタックちゃんからこんにちは',
  'balloon.looking': '見ています',
  'balloon.lookAway': 'よそ見',
  'balloon.moving': '動いています...',
  'balloon.servoError': 'サーボエラー',
  'balloon.playingTone': '音を再生中...',
  'balloon.toneComplete': '再生完了',
  'balloon.toneError': '再生エラー',
  'balloon.recording': '録音中...',
  'balloon.recordFailed': '録音失敗',
  'balloon.playing': '再生中...',
  'balloon.playbackComplete': '再生完了',
  'balloon.recordedBytes': '{bytes}バイト録音しました',
  'balloon.audioError': 'オーディオエラー',
  'speech.sample': 'こんにちわ。すたっくちゃんです。',
})

let currentLocale: SupportedLocale = DEFAULT_LOCALE

export function normalizeLocale(value: unknown): SupportedLocale | undefined {
  if (typeof value !== 'string') return undefined
  const language = value.trim().toLowerCase().split(/[-_]/, 1)[0]
  if (language === 'ja') return 'ja'
  if (language === 'en') return 'en'
  if (language === 'zh') return 'zh-CN'
  if (language === 'pt') return 'pt-BR'
  return undefined
}

export function setLocalizationLanguage(value: unknown): SupportedLocale {
  currentLocale = normalizeLocale(value) ?? DEFAULT_LOCALE
  return currentLocale
}

export const initializeLocalization = setLocalizationLanguage

export function getLocalizationLanguage(): SupportedLocale {
  return currentLocale
}

export function localize(key: string, values: LocalizationValues = {}): string {
  const message = currentLocale === 'ja' ? (japanese[key] ?? key) : key
  return message.replace(/\{([A-Za-z][A-Za-z0-9_]*)\}/g, (placeholder, name: string) =>
    Object.hasOwn(values, name) ? String(values[name]) : placeholder,
  )
}

export function createI18nCapability(): I18nCapability {
  return Object.freeze({
    get locale() {
      return currentLocale
    },
    localize,
  })
}
