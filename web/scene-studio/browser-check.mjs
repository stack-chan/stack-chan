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
    ['desktop', { viewport: { width: 1366, height: 900 } }],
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
  async function centerOf(marker) {
    await marker.scrollIntoViewIfNeeded()
    const bounds = await marker.boundingBox()
    assert.ok(bounds, 'key marker is visible')
    return { x: bounds.x + bounds.width / 2, y: bounds.y + bounds.height / 2 }
  }
  async function pressCenter(marker) {
    const { x, y } = await centerOf(marker)
    if (name === 'mobile') await page.touchscreen.tap(x, y)
    else await page.mouse.click(x, y)
    assert.equal(await marker.getAttribute('aria-pressed'), 'true', 'the key under the pointer is selected')
  }
  async function waitForVisibleCursor() {
    await page.waitForFunction(() => {
      const viewport = document.querySelector('.scene-studio-timeline-scroll')
      const label = viewport.querySelector('.scene-studio-ruler-label').getBoundingClientRect()
      const head = viewport.querySelector('.scene-studio-playhead').getBoundingClientRect()
      return head.left >= label.right && head.right <= viewport.getBoundingClientRect().right
    })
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
  const near = name === 'desktop' ? 3900 : 3600
  await applyTime(near)
  const earlier = diamond('表情', near)
  const later = diamond('表情', 4000)
  // A selected key and its neighbor have overlapping visual hit areas at these widths.
  await earlier.press('Enter')
  assert.equal(await earlier.getAttribute('aria-pressed'), 'true')
  await pressCenter(later)
  assert.equal(await cursor.inputValue(), '4000')

  const cueExpression = (source, atMs) => timelineFrom(source).cues.find((cue) => cue.atMs === atMs).frame.expression
  const before = await sourceField.inputValue()
  const expression = choice('表情')
  const previous = await expression.inputValue()
  await expression.selectOption('ANGRY')
  const after = await sourceField.inputValue()
  assert.notEqual(cueExpression(after, 4000), cueExpression(before, 4000), 'the clicked key edits the export')
  assert.equal(cueExpression(after, near), cueExpression(before, near), 'the neighboring key is untouched')
  await expression.selectOption(previous)
  await pressCenter(earlier)
  assert.equal(await cursor.inputValue(), String(near))
  await pressCenter(later)

  for (let i = 0; i < 3; i += 1) await button('拡大').click()
  await main.getByText('300%', { exact: true }).waitFor()
  await waitForVisibleCursor()
  assert.equal(await cursor.inputValue(), '4000', 'zoom keeps the editing cursor at the selected key')
  for (let i = 0; i < 3; i += 1) await button('縮小').click()

  await pressCenter(group(near))
  await applyTime(2500)
  assert.equal(await group(2000).count(), 0)
  assert.equal(await group(near).count(), 0)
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
  if (name === 'desktop') {
    const marker = diamond('エフェクト', 3200)
    const { x, y } = await centerOf(marker)
    const lane = await marker.locator('..').boundingBox()
    assert.ok(lane)
    await page.mouse.move(x, y)
    await page.mouse.down()
    await page.mouse.move(x + (lane.width * 330) / 6000, y, { steps: 6 })
    await page.mouse.up()
    assert.equal(await diamond('エフェクト', 3200).count(), 0)
    assert.equal(await diamond('エフェクト', 3500).getAttribute('aria-pressed'), 'true', 'the drag snaps to 3500 ms')
    assert.equal(await cursor.inputValue(), '3500')
  }
  await button('キーを削除').click()
  assert.equal(await diamond('エフェクト', 3200).count(), 0)
  assert.equal(await diamond('エフェクト', 3500).count(), 0)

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

  const regions = canvasRegions(cues)
  await cursor.press('Home')
  const bookFrame = await observeHostFrames(page, regions, 'book')
  await group(4000).click()
  await cursor.press('ArrowLeft')
  assert.equal(await cursor.inputValue(), '3999')
  const editedFrame = await observeHostFrames(page, regions, 'edited')
  await cursor.press('ArrowRight')
  assert.equal(await cursor.inputValue(), '4000')
  const pointFrame = await observeHostFrames(page, regions, 'point')
  assert.equal(await preview.getAttribute('data-preview-archive'), null, 'idle scrubbing keeps the base Host')
  await group(2500).click()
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

  for (let i = 0; i < 3; i += 1) await button('拡大').click()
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
  const frames = await observeHostFrames(page, regions)
  await status('finished').waitFor()
  assert.equal(await cursor.inputValue(), '2500', 'WASM playback leaves editing cursor alone')
  await waitForVisibleCursor()
  for (let i = 0; i < 3; i += 1) await button('縮小').click()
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
    const screenshots = {
      ...frames,
      'scrub-book': bookFrame.book,
      'scrub-edited': editedFrame.edited,
      'scrub-point': pointFrame.point,
    }
    for (const [stage, frame] of Object.entries(screenshots)) {
      await writeFile(new URL(`${name}-host-${stage}.png`, artifacts), Buffer.from(frame.split(',')[1], 'base64'))
    }
  }
  console.log(
    `${name} passed: timeline edits, copied TypeScript, idle Host scrubbing, WASM playback and output release (${archive})`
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

async function observeHostFrames(page, regions, idleStage) {
  try {
    const result = await page.waitForFunction(
      ({ regions, keepPng, idleStage }) => {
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
        const pointing = book < 10 && openLeft < 20 && point > 80
        const appears = {
          book: book > 700 && holdingLeft > 80 && holdingRight > 80 && effect < 10 && brightEyes,
          edited: openBook && slantedEyes,
          idea: pointing && effect > 30,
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
        if (idleStage) {
          const visible = idleStage === 'point' ? pointing : appears[idleStage]
          return host.dataset.previewStatus === 'idle' && visible
            ? { [idleStage]: keepPng ? canvas.toDataURL() : '' }
            : false
        }
        // Sample continuously so that animated frames cannot pass between browser commands.
        const frames = (window.sceneStudioBrowserFrames ??= {})
        for (const [stage, visible] of Object.entries(appears)) {
          if (visible && !(stage in frames)) frames[stage] = keepPng ? canvas.toDataURL() : ''
        }
        return Object.keys(frames).length === Object.keys(appears).length && frames
      },
      { regions, keepPng: Boolean(artifacts), idleStage },
      { polling: 40, timeout: 15_000 }
    )
    return result.jsonValue()
  } catch (error) {
    if (idleStage) throw new Error(`Idle Host canvas did not show the ${idleStage} frame`, { cause: error })
    const stages = await page.evaluate(() => Object.keys(window.sceneStudioBrowserFrames ?? {}))
    throw new Error(`Host canvas observations did not complete. Observed: ${stages.join(', ')}`, { cause: error })
  }
}
