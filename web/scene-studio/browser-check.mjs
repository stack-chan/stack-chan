import assert from 'node:assert/strict'
import { mkdir, writeFile } from 'node:fs/promises'
import { fileURLToPath } from 'node:url'
import { chromium } from 'playwright-core'
import { resolveChromium } from '../test-preview-server.mjs'

const baseUrl = process.env.STACKCHAN_SCENE_TEST_URL
if (!baseUrl) throw new Error('Set STACKCHAN_SCENE_TEST_URL to the local Vite home page URL')

const artifacts =
  process.env.STACKCHAN_SCENE_TEST_ARTIFACTS === '1'
    ? new URL('../node_modules/.cache/scene-studio-browser/', import.meta.url)
    : null
if (artifacts) await mkdir(artifacts, { recursive: true })

const browser = await chromium.launch({ executablePath: resolveChromium(), headless: true })
try {
  for (const [name, options] of [
    ['desktop', { viewport: { width: 1280, height: 900 } }],
    ['mobile', { viewport: { width: 390, height: 844 }, isMobile: true, hasTouch: true }],
  ]) {
    const context = await browser.newContext({ ...options, locale: 'ja-JP' })
    try {
      await checkStudio(context, name)
    } finally {
      await context.close()
    }
  }
} finally {
  await browser.close()
}

async function checkStudio(context, name) {
  // Capture the copy button's browser API call without touching the host clipboard.
  await context.addInitScript(() => {
    Object.defineProperty(navigator, 'clipboard', {
      value: {
        writeText: async (source) => {
          window.copiedSceneSource = source
        },
      },
    })
  })
  const page = await context.newPage()
  page.setDefaultTimeout(8_000)
  const errors = []
  page.on('pageerror', (error) => errors.push(error.message))

  const home = await page.goto(baseUrl)
  assert.ok(home?.ok(), 'web home is available')
  await page
    .getByRole('main')
    .getByRole('link', { name: /Scene Studio/ })
    .click()
  assert.match(new URL(page.url()).pathname, /\/scene-studio\/$/)
  await page.getByRole('heading', { name: 'Scene Studio', exact: true }).waitFor()

  const preview = page.locator('[data-scene-preview]')
  const scrubber = page.getByRole('slider', { name: '再生位置', exact: true })
  const key = (number) => page.getByRole('button', { name: new RegExp(`キーフレーム ${number}\\b`) })
  const button = (label) => page.getByRole('button', { name: label, exact: true })
  const field = (label) => page.getByLabel(label, { exact: true })
  const choice = (label) => page.getByRole('combobox', { name: label, exact: true })
  const assertFrame = async (expected, handCount) => {
    const actual = await preview.evaluate(({ dataset }) => ({
      expression: dataset.expression,
      hands: dataset.hands,
      prop: dataset.prop,
      effect: dataset.effect || null,
    }))
    assert.deepEqual(actual, expected)
    assert.equal(
      await preview.locator('.scene-studio-sprite:visible:has(> .scene-studio-sprite-inner:visible)').count(),
      handCount,
      'visible hand sprites'
    )
  }
  const book = { expression: 'NEUTRAL', hands: 'book', prop: 'book', effect: null }
  const think = { expression: 'DOUBTFUL', hands: 'think', prop: 'none', effect: 'thinking' }
  const idea = { expression: 'HAPPY', hands: 'point', prop: 'none', effect: 'idea' }

  assert.equal(await scrubber.inputValue(), '0')
  await assertFrame(book, 2)
  if (artifacts) {
    await page.screenshot({ path: fileURLToPath(new URL(`${name}.png`, artifacts)), fullPage: true })
  }
  await key(2).click()
  assert.equal(await scrubber.inputValue(), '2000')
  await assertFrame(think, 1)
  await key(3).click()
  assert.equal(await scrubber.inputValue(), '4000')
  await assertFrame(idea, 1)

  await key(2).click()
  await field('時刻（ms）').fill('2500')
  await button('時刻を適用').click()
  await choice('表情').selectOption('SAD')
  await choice('手のポーズ').selectOption('open')
  await choice('小道具').selectOption('book')
  const edited = { expression: 'SAD', hands: 'open', prop: 'book', effect: 'thinking' }
  await key(2).click()
  assert.equal(await scrubber.inputValue(), '2500')
  await assertFrame(edited, 2)

  await scrubber.press('ArrowLeft')
  assert.equal(await scrubber.inputValue(), '2499')
  await assertFrame(book, 2)
  await scrubber.press('ArrowRight')
  assert.equal(await scrubber.inputValue(), '2500')
  await assertFrame(edited, 2)

  await button('再生').click()
  await page.waitForFunction((slider) => slider.valueAsNumber > 2500, await scrubber.elementHandle())
  await button('一時停止').click()
  const paused = await scrubber.inputValue()
  assert.ok(Number(paused) > 2500, 'the playhead advanced from the edited time')
  assert.equal(
    await scrubber.evaluate(
      (slider) =>
        new Promise((resolve) => {
          requestAnimationFrame(() => requestAnimationFrame(() => resolve(slider.value)))
        })
    ),
    paused,
    'the playhead stops advancing when paused'
  )

  const source = await page.getByRole('textbox', { name: 'MOD コード', exact: true }).inputValue()
  await button('コードをコピー').click()
  await page.waitForFunction(() => typeof window.copiedSceneSource === 'string')
  assert.equal(await page.evaluate(() => window.copiedSceneSource), source)
  const timelineJson = /const timeline: Timeline = (\{[\s\S]*?\n\})/.exec(source)?.[1]
  assert.ok(timelineJson, 'copied source contains the Scene timeline')
  const { cues } = JSON.parse(timelineJson)
  assert.deepEqual(
    cues.map(({ atMs }) => atMs),
    [0, 2500, 4000]
  )
  assert.equal(cues[1].frame.expression, 2, 'the edited SAD expression was exported')
  assert.equal(cues[1].frame.hands.left.shape, 'open')
  assert.equal(cues[1].frame.hands.right.shape, 'open')
  assert.deepEqual(cues[1].frame.object, cues[0].frame.object, 'the edited book matches the opening prop')
  assert.ok(cues[1].frame.object, 'the edited prop was exported')

  assert.ok(await page.evaluate(() => document.documentElement.scrollWidth <= innerWidth), 'no page overflow')
  assert.deepEqual(errors, [], 'no unhandled page errors')
  if (artifacts) {
    await writeFile(new URL(`${name}-scene.ts`, artifacts), source)
  }
  console.log(`${name} passed: home navigation, sample, edits, boundary scrub, play/pause and copied code`)
}
