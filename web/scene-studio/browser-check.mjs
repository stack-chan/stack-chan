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

const toolsWasmPath = /\/tools(?:-[^/]+)?\.wasm$/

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
  // Use the real Copy button while keeping its payload off the host clipboard.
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
  page.setDefaultTimeout(10_000)
  const errors = []
  const traces = []
  const toolsRequests = []
  const isTools = (url) => toolsWasmPath.test(url.pathname)
  page.on('pageerror', (error) => errors.push(error.message))
  page.on('console', (message) => traces.push(message.text()))
  context.on('request', (request) => {
    if (toolsWasmPath.test(new URL(request.url()).pathname)) toolsRequests.push(request)
  })

  const home = await page.goto(baseUrl)
  assert.ok(home?.ok(), 'web home is available')
  const main = page.getByRole('main')
  await main.getByRole('link', { name: /Scene Studio/ }).click()
  assert.match(new URL(page.url()).pathname, /\/scene-studio\/$/)
  await main.getByRole('heading', { name: 'Scene Studio', exact: true }).waitFor()

  const preview = main.locator('[data-scene-preview]')
  const status = (value) => main.locator(`[data-scene-preview][data-preview-status="${value}"]`)
  async function waitForPlayback() {
    await status('playing').or(status('error')).waitFor({ timeout: 35_000 })
    assert.equal(await preview.getAttribute('data-preview-status'), 'playing', await preview.innerText())
  }
  const build = main.getByRole('button', { name: /Build & play|ビルドして再生/ })
  const stop = main.getByRole('button', { name: /^(Stop|停止)$/ })
  const sourceField = main.getByRole('textbox', { name: 'MOD コード', exact: true })
  const cursor = main.getByRole('slider', { name: '編集カーソル', exact: true })
  const button = (label) => main.getByRole('button', { name: label, exact: true })
  const group = (at) => button(`時刻グループ ${at} ms`)
  const diamond = (track, at) => button(`${track}・${at} ms`)
  const field = (label) => main.getByRole('spinbutton', { name: label, exact: true })
  const choice = (label) => main.getByRole('combobox', { name: label, exact: true })
  const tracks = ['表情', '手のポーズ', '小道具', 'エフェクト']
  async function applyTime(at) {
    await field('時刻（ms）').fill(String(at))
    await button('時刻を適用').click()
  }

  await status('idle').waitFor()
  assert.equal(await cursor.inputValue(), '0')
  assert.equal(timelineFrom(await sourceField.inputValue()).durationMs, 6000)
  for (const at of [0, 2000, 4000]) {
    for (const track of tracks) {
      assert.equal(await diamond(track, at).count(), 1, `opening sample has ${track} at ${at} ms`)
    }
  }
  await group(2000).click()
  await applyTime(2500)
  assert.equal(await group(2000).count(), 0)
  for (const track of tracks) {
    assert.equal(await diamond(track, 2500).count(), 1, `group move preserved ${track}`)
  }

  for (const [track, value] of [
    ['表情', 'SAD'],
    ['手のポーズ', 'open'],
    ['小道具', 'book'],
    ['エフェクト', 'idea'],
  ]) {
    await diamond(track, 2500).click()
    await choice(track).selectOption(value)
  }
  assert.equal(await cursor.inputValue(), '2500')
  await cursor.press('ArrowLeft')
  assert.equal(await cursor.inputValue(), '2499')
  await cursor.press('ArrowRight')
  assert.equal(await cursor.inputValue(), '2500')

  await cursor.press('Home')
  await cursor.press('ArrowRight')
  assert.equal(await cursor.inputValue(), '1')
  await button('キーを追加').click()
  assert.equal(await diamond('エフェクト', 1).count(), 1)
  await applyTime(3200)
  assert.equal(await diamond('エフェクト', 1).count(), 0)
  assert.equal(await diamond('エフェクト', 3200).count(), 1)
  assert.equal(await diamond('表情', 3200).count(), 0, 'a track key moves independently')
  await button('キーを削除').click()
  assert.equal(await diamond('エフェクト', 3200).count(), 0)

  await field('長さ（ms）').fill('6500')
  await button('長さを適用').click()
  assert.equal(await cursor.getAttribute('max'), '6500')
  await group(2500).click()
  assert.equal(await cursor.inputValue(), '2500')

  const source = await sourceField.inputValue()
  await button('コードをコピー').click()
  await page.waitForFunction(() => typeof window.copiedSceneSource === 'string')
  assert.equal(await page.evaluate(() => window.copiedSceneSource), source)
  const { durationMs, cues } = timelineFrom(source)
  assert.equal(durationMs, 6500)
  assert.deepEqual(
    cues.map(({ atMs }) => atMs),
    [0, 2500, 4000]
  )
  const edited = cues[1].frame
  assert.equal(edited.expression, 2)
  assert.equal(edited.hands.left.shape, 'open')
  assert.equal(edited.hands.right.shape, 'open')
  assert.ok(edited.object)
  assert.deepEqual(edited.object, cues[0].frame.object)
  assert.equal(edited.effect, 'idea')

  await status('idle').waitFor()
  assert.equal(toolsRequests.length, 0, 'scrubbing and editing do not load the compiler')
  if (name === 'desktop') {
    let blocked = false
    const route = (requestRoute) => {
      blocked = true
      return requestRoute.abort('failed')
    }
    await context.route(isTools, route)
    try {
      await build.click()
      await status('error').waitFor({ timeout: 30_000 })
      assert.equal(blocked, true, 'error was caused by the blocked compiler')
      assert.equal(await preview.getAttribute('data-preview-archive'), null, 'failed build has no archive')
    } finally {
      await context.unroute(isTools, route)
    }
  }

  const tools = page.waitForResponse(
    (response) => response.ok() && toolsWasmPath.test(new URL(response.url()).pathname)
  )
  await build.click()
  const wasm = await (await tools).body()
  assert.deepEqual(Array.from(wasm.subarray(0, 4)), [0, 97, 115, 109], 'compiler response is real WebAssembly')
  await waitForPlayback()
  const archive = await preview.getAttribute('data-preview-archive')
  const token = /^scene-studio-(.+)\.xsa$/.exec(archive ?? '')?.[1]
  assert.ok(token, 'a Scene Studio XSA was installed')
  assert.ok(traces.some((line) => /\[bridge\] launch/.test(line) && /hasArchive:\s*true/.test(line)))
  const frames = await observePlayback(page, canvasRegions(cues))
  await status('finished').waitFor()
  assert.equal(await cursor.inputValue(), '2500', 'WASM playback leaves editing cursor alone')
  assert.ok(
    traces.some((line) => line.includes(`[scene-studio:${token}] started`)),
    'Host emitted Scene start trace'
  )
  assert.ok(
    traces.some((line) => line.includes(`[scene-studio:${token}] finished`)),
    'Host emitted Scene finish trace'
  )

  // Editing invalidates the old preview. A subsequent build can also be stopped.
  if (name === 'desktop') {
    const requestCount = toolsRequests.length
    await diamond('表情', 2500).click()
    await choice('表情').selectOption('NEUTRAL')
    await status('idle').waitFor()
    assert.equal(await preview.getAttribute('data-preview-archive'), null)
    assert.equal(toolsRequests.length, requestCount, 'editing a finished Scene does not rebuild it')
    await build.click()
    await waitForPlayback()
    await stop.click()
    await status('idle').waitFor()
    assert.equal(await preview.getAttribute('data-preview-archive'), null)
  }

  assert.ok(await page.evaluate(() => document.documentElement.scrollWidth <= innerWidth), 'no page overflow')
  assert.deepEqual(errors, [], 'no unhandled page errors')
  if (artifacts) {
    await page.screenshot({ path: fileURLToPath(new URL(`${name}.png`, artifacts)), fullPage: true })
    await writeFile(new URL(`${name}-scene.ts`, artifacts), source)
    for (const [stage, frame] of Object.entries(frames)) {
      await writeFile(new URL(`${name}-host-${stage}.png`, artifacts), Buffer.from(frame.split(',')[1], 'base64'))
    }
  }
  console.log(
    `${name} passed: timeline edits, copied TypeScript, real Host WASM playback and output release (${archive})`
  )
}

function timelineFrom(source) {
  const json = /const timeline: Timeline = (\{[\s\S]*?\n\})/.exec(source)?.[1]
  assert.ok(json, 'export contains a typed Scene timeline')
  return JSON.parse(json)
}

function canvasRegions(cues) {
  const around = (
    {
      pose: {
        position: { x, y },
      },
    },
    size
  ) => [x - size / 2, y - size / 2, size, size]
  return {
    book: [140, 183, 40, 20],
    effect: [16, 0, 56, 64],
    leftEye: [77, 76, 26, 37],
    rightEye: [217, 76, 26, 37],
    holdingLeft: around(cues[0].frame.hands.left, 42),
    holdingRight: around(cues[0].frame.hands.right, 42),
    openLeft: around(cues[1].frame.hands.left, 46),
    openRight: around(cues[1].frame.hands.right, 46),
    point: around(cues[2].frame.hands.right, 40),
  }
}

async function observePlayback(page, regions) {
  try {
    const result = await page.waitForFunction(
      ({ regions, keepPng }) => {
        const host = document.querySelector('[data-scene-preview]')
        const canvas = host?.querySelector('canvas[aria-hidden="true"]')
        if (!canvas || canvas.width !== 320 || canvas.height !== 240) return false
        const pixels = canvas.getContext('2d').getImageData(0, 0, canvas.width, canvas.height).data
        const measure = (region, predicate) => {
          const [x, y, width, height] = regions[region]
          let count = 0
          let sumX = 0
          let minX = Infinity
          let maxX = -Infinity
          for (let row = y; row < y + height; row += 1) {
            for (let col = x; col < x + width; col += 1) {
              const i = (row * canvas.width + col) * 4
              if (pixels[i + 3] > 200 && predicate(pixels[i], pixels[i + 1], pixels[i + 2])) {
                count += 1
                sumX += col
                minX = Math.min(minX, col)
                maxX = Math.max(maxX, col)
              }
            }
          }
          return { count, skew: count ? sumX / count - (minX + maxX) / 2 : 0 }
        }
        const light = (r, g, b) => r > 175 && g > 175 && b > 175
        const book = measure('book', (r, g, b) => r > 145 && r - g > 42 && g - b > 25).count
        const effect = measure('effect', (r, g, b) => r > 45 && g > 28 && g - b > 12 && r - b > 20).count
        const leftEye = measure('leftEye', light)
        const rightEye = measure('rightEye', light)
        const openLeft = measure('openLeft', light).count
        const openRight = measure('openRight', light).count
        const point = measure('point', light).count
        const holdingLeft = measure('holdingLeft', light).count
        const holdingRight = measure('holdingRight', light).count
        const brightEyes = leftEye.count > 90 && rightEye.count > 90
        // SAD clips the outer upper parts, shifting the bright pixels inward.
        const slantedEyes = brightEyes && leftEye.skew - rightEye.skew > 0.4
        const openBook = book > 700 && openLeft > 80 && openRight > 80
        const appears = {
          book: book > 700 && holdingLeft > 80 && holdingRight > 80 && effect < 10 && brightEyes,
          edited: openBook && slantedEyes,

          idea: book < 10 && openLeft < 20 && point > 80 && effect > 30,
          released:
            host.dataset.previewStatus === 'finished' &&
            book < 10 &&
            effect < 10 &&
            openLeft < 20 &&
            openRight < 20 &&
            point < 20 &&
            holdingLeft < 20 &&
            holdingRight < 20 &&
            brightEyes,
        }
        // Sample continuously so that animated frames cannot pass between browser commands.
        const frames = (window.sceneStudioBrowserFrames ??= {})
        for (const [stage, visible] of Object.entries(appears)) {
          if (visible && !(stage in frames)) frames[stage] = keepPng ? canvas.toDataURL() : ''
        }
        return Object.keys(frames).length === Object.keys(appears).length && frames
      },
      { regions, keepPng: Boolean(artifacts) },
      { polling: 40, timeout: 15_000 }
    )
    return result.jsonValue()
  } catch (error) {
    const stages = await page.evaluate(() => Object.keys(window.sceneStudioBrowserFrames ?? {}))
    throw new Error(`Host canvas observations did not complete. Observed: ${stages.join(', ')}`, { cause: error })
  }
}
