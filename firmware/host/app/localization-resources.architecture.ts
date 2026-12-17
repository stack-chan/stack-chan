import assert from 'node:assert/strict'
import { readFileSync } from 'node:fs'
import { join } from 'node:path'
import test from 'node:test'
import * as fontkit from 'fontkit'

const locales = ['ja', 'en', 'zh-CN', 'pt-BR'] as const
const cjkLocales = ['ja', 'en', 'zh-CN'] as const
const firmwareRoot = process.cwd()
const catalogs = Object.fromEntries(
  locales.map((locale) => [
    locale,
    JSON.parse(readFileSync(join(firmwareRoot, 'host', 'app', 'strings', `${locale}.json`), 'utf8')) as Record<
      string,
      string
    >,
  ]),
) as Record<(typeof locales)[number], Record<string, string>>

function placeholders(value: string): string[] {
  return [...value.matchAll(/\{([A-Za-z][A-Za-z0-9_]*)\}/g)].map((match) => match[1]).sort()
}

// Firmware resources use stable semantic keys, so placeholder names are an
// explicit contract rather than being embedded in the key text.
const placeholderContracts: Record<string, string[]> = {
  'balloon.recordedBytes': ['bytes'],
  'mods.confirm': ['name'],
  'settings.volumeValue': ['percent'],
  'settings.wifiStatus': ['status'],
  'splash.connecting': ['attempt', 'maxAttempts'],
}

test('firmware localization catalogs have matching keys and placeholders', () => {
  const japaneseKeys = Object.keys(catalogs.ja).sort()
  for (const locale of locales.slice(1)) {
    assert.deepEqual(Object.keys(catalogs[locale]).sort(), japaneseKeys, `${locale} keys`)
  }
  for (const key of japaneseKeys) {
    for (const locale of locales) {
      assert.deepEqual(placeholders(catalogs[locale][key]), placeholderContracts[key] ?? [], `${locale}: ${key}`)
    }
  }
})

const printableAscii = Array.from({ length: 95 }, (_, index) => index + 32)

function requiredCatalogCodePoints(localesToCheck: readonly string[]): Set<number> {
  return new Set(
    [
      ...printableAscii,
      ...localesToCheck.flatMap((locale) =>
        [...Object.values(catalogs[locale as keyof typeof catalogs]).join('')].map((character) =>
          character.codePointAt(0),
        ),
      ),
    ].filter(
      (codePoint): codePoint is number => codePoint !== undefined && !/\s/u.test(String.fromCodePoint(codePoint)),
    ),
  )
}

test('the Simplified Chinese UI font covers every localized firmware glyph', () => {
  const font = fontkit.openSync(
    join(firmwareRoot, 'host', 'modules', 'ui', 'assets', 'fonts', 'StackchanCJK-Regular.ttf'),
  )
  const supported = new Set(font.characterSet)
  const missing = [...requiredCatalogCodePoints(cjkLocales)]
    .filter((codePoint) => !supported.has(codePoint))
    .map((codePoint) => String.fromCodePoint(codePoint))
  assert.deepEqual(missing, [])
})

test('the Latin UI font covers every pt-BR glyph', () => {
  const font = fontkit.openSync(
    join(firmwareRoot, 'host', 'modules', 'ui', 'assets', 'fonts', 'StackchanLatin-Regular.ttf'),
  )
  const supported = new Set(font.characterSet)
  const missing = [...requiredCatalogCodePoints(['pt-BR'])]
    .filter((codePoint) => !supported.has(codePoint))
    .map((codePoint) => String.fromCodePoint(codePoint))
  assert.deepEqual(missing, [])
})
