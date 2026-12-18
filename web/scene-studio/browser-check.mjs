import assert from 'node:assert/strict'
import { mkdir, readFile, writeFile } from 'node:fs/promises'
import { stripTypeScriptTypes } from 'node:module'
import { fileURLToPath } from 'node:url'
import { runInNewContext } from 'node:vm'
import { strFromU8, unzipSync } from 'fflate'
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
  const context = await browser.newContext({ viewport: { width: 1366, height: 900 }, locale: 'ja-JP' })
  try {
    await checkDocument(context)
  } finally {
    await context.close()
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
  const cursor = main.getByRole('slider', { name: '編集カーソル', exact: true })
  const button = (label) => main.getByRole('button', { name: label, exact: true })
  const group = (at) => button(`時刻グループ ${at} ms`)
  const diamond = (track, at) => button(`${track}・${at} ms`)
  const field = (label) => main.getByRole('spinbutton', { name: label, exact: true })
  const choice = (label) => main.getByRole('combobox', { name: label, exact: true })
  const handsTrack = '手と小道具'
  const neckTrack = '首のポーズ'
  const tracks = ['表情', handsTrack, 'エフェクト']
  const placedHand = { shape: 'point', pose: { position: { x: 50, y: 191 }, rotation: { r: Math.PI / 2 } } }
  const editedNeck = { yaw: Math.PI / 6, pitch: -Math.PI / 9 }
  async function applyTime(at) {
    await field('時刻（ms）').fill(String(at))
    await button('時刻を適用').click()
  }
  async function centerOf(marker, fraction = 0.5) {
    await marker.scrollIntoViewIfNeeded()
    await marker.evaluate((control) => {
      const preview = document.querySelector('.scene-studio-preview-panel')
      if (control.getBoundingClientRect().top < preview.getBoundingClientRect().bottom) {
        control.scrollIntoView({ block: 'center', inline: 'nearest' })
      }
    })
    const bounds = await marker.boundingBox()
    assert.ok(bounds, 'key marker is visible')
    return { x: bounds.x + bounds.width * fraction, y: bounds.y + bounds.height / 2 }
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
  if (name === 'mobile') {
    const inspector = button('キーの編集')
    assert.equal(await inspector.getAttribute('aria-expanded'), 'false')
    await pressCenter(diamond('表情', 2000))
    assert.equal(await inspector.getAttribute('aria-expanded'), 'true', 'a touch selection opens the inspector')
    await field('時刻（ms）').waitFor()
    await inspector.click()
    await field('時刻（ms）').waitFor({ state: 'hidden' })
    await pressCenter(group(0))
    await field('時刻（ms）').scrollIntoViewIfNeeded()
    const bounds = await preview.boundingBox()
    assert.ok(
      bounds && bounds.y >= 0 && bounds.y + bounds.height <= page.viewportSize().height,
      'the simulator remains in the viewport while editing a key'
    )
  }
  assert.equal(await cursor.inputValue(), '0')
  assert.equal(timelineFrom(await readExport(page)).durationMs, 6000)
  assert.equal(await button(`${handsTrack} トラック`).count(), 1)
  assert.equal(await button('小道具 トラック').count(), 0)
  assert.equal(await button(`${neckTrack} トラック`).count(), 1)
  for (const at of [0, 2000, 4000]) {
    for (const track of tracks) {
      assert.equal(await diamond(track, at).count(), 1, `opening sample has ${track} at ${at} ms`)
    }
  }
  if (name === 'desktop') {
    const atMs = 1234
    const snappedTime = 1200
    const opening = timelineFrom(await readExport(page))
    async function doubleClickLane(track, offsetX = 0) {
      const lane = main.locator(`[data-track="${track}"] .scene-studio-lane-inset`)
      const { x, y } = await centerOf(lane, atMs / opening.durationMs)
      await page.mouse.dblclick(x + offsetX, y)
    }

    await pressCenter(group(4000))
    await doubleClickLane('effect')
    assert.equal(await cursor.inputValue(), String(snappedTime), 'a double click snaps using the timeline grid')
    assert.equal(await diamond('エフェクト', snappedTime).getAttribute('aria-pressed'), 'true')
    assert.equal(await diamond('表情', snappedTime).count(), 0, 'only the clicked lane gets a key')
    const added = timelineFrom(await readExport(page))
    assert.deepEqual(added.cues.find((cue) => cue.atMs === snappedTime).frame, { effect: null })

    // A nearby existing cue wins over the grid even when it was placed off-grid.
    await applyTime(atMs)
    await doubleClickLane('expression', 3)
    assert.equal(await group(atMs).count(), 1)
    assert.equal(await diamond('表情', atMs).getAttribute('aria-pressed'), 'true')
    const combinedSource = await readExport(page)
    const combined = timelineFrom(combinedSource)
    assert.equal(combined.cues.length, added.cues.length, 'two tracks share one cue at the same time')
    assert.deepEqual(combined.cues.find((cue) => cue.atMs === atMs).frame, {
      expression: opening.cues[0].frame.expression,
      effect: null,
    })

    for (const [track, label] of [
      ['expression', '表情'],
      ['effect', 'エフェクト'],
    ]) {
      await doubleClickLane(track)
      assert.equal(await diamond(label, atMs).count(), 1, 'an occupied lane keeps its key')
      assert.equal(await readExport(page), combinedSource, 'a duplicate leaves the exported scene unchanged')
      assert.equal(await main.locator('#scene-key-error').count(), 0, 'a duplicate does not surface an edit error')
    }
    for (const label of ['エフェクト', '表情']) {
      await pressCenter(diamond(label, atMs))
      await button('キーを削除').click()
    }
    assert.equal(await group(atMs).count(), 0)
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
  const before = await readExport(page)
  const expression = choice('表情')
  const previous = await expression.inputValue()
  await expression.selectOption('ANGRY')
  const after = await readExport(page)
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
    [handsTrack, 'open'],
    ['エフェクト', 'idea'],
  ]) {
    await diamond(track, 2500).click()
    await choice(track).selectOption(value)
  }
  await diamond(handsTrack, 2500).click()
  await choice(handsTrack).selectOption('custom')
  await main.getByRole('checkbox', { name: '左手を表示', exact: true }).check()
  await main.getByRole('checkbox', { name: '右手を表示', exact: true }).check()
  await choice('左手の開き方').selectOption(placedHand.shape)
  await field('左手の X 座標').fill(String(placedHand.pose.position.x))
  await field('左手の Y 座標').fill(String(placedHand.pose.position.y))
  await choice('左手の向き').selectOption('90')
  await choice('右手の開き方').selectOption('open')

  await button(`${neckTrack} トラック`).click()
  await button('キーを追加').click()
  assert.equal(await diamond(neckTrack, 2500).count(), 1)
  await field('首のヨー（度）').fill('30')
  await field('首のピッチ（度）').fill('-20')
  await diamond('エフェクト', 2500).click()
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

  const source = await readExport(page, { copy: true })
  const { durationMs, cues } = timelineFrom(source)
  assert.equal(durationMs, 6500)
  assert.deepEqual(
    cues.map(({ atMs }) => atMs),
    [0, 2500, 4000]
  )
  const edited = cues[1].frame
  assert.equal(edited.expression, 2)
  assert.deepEqual(edited.hands.left, placedHand)
  assert.equal(edited.hands.right.shape, 'open')
  assert.equal(edited.object, null, 'placing hands replaces the previous book')
  assert.equal(edited.effect, 'idea')
  assert.ok(posesMatch(edited.neck, editedNeck), 'degrees are exported in Host radians')

  const regions = canvasRegions(cues)
  await cursor.press('Home')
  const bookFrame = await observeHostFrames(page, regions, 'book')
  await Promise.all([waitForNeckDriver(page, editedNeck), pressCenter(group(2500))])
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
  const playbackNeck = waitForNeckDriver(page, editedNeck)
  await build.click()
  const wasm = await (await tools).body()
  assert.deepEqual(Array.from(wasm.subarray(0, 4)), [0, 97, 115, 109], 'compiler response is real WebAssembly')
  await waitForPlayback()
  const archive = await preview.getAttribute('data-preview-archive')
  const token = /^scene-studio-(.+)\.xsa$/.exec(archive ?? '')?.[1]
  assert.ok(token, 'a Scene Studio XSA was installed')
  assert.ok(traces.some((line) => /\[bridge\] launch/.test(line) && /hasArchive:\s*true/.test(line)))
  const [frames] = await Promise.all([observeHostFrames(page, regions), playbackNeck])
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

  const readingSource = await readExport(page)
  await choice('サンプル').selectOption('scene')
  const originalScene = timelineFrom(await readExport(page))
  assert.equal(originalScene.durationMs, 1600)
  assert.deepEqual(
    originalScene.cues.map(({ atMs }) => atMs),
    [0, 500, 1300]
  )
  assert.equal(originalScene.cues[1].frame.effect, 'idea')
  assert.deepEqual(originalScene.cues[1].frame.neck, { yaw: 0.15, pitch: -0.35 })
  await Promise.all([waitForNeckDriver(page, originalScene.cues[1].frame.neck), group(500).click()])
  await observeSampleFrame(page, 'scene')

  await choice('サンプル').selectOption('heart')
  const heartScene = timelineFrom(await readExport(page))
  assert.equal(heartScene.durationMs, 1200)
  assert.deepEqual(
    heartScene.cues.map(({ atMs, frame }) => [atMs, frame.effect]),
    [
      [0, 'heart'],
      [600, null],
    ]
  )
  await observeSampleFrame(page, 'heart')
  await choice('サンプル').selectOption('reading')
  assert.equal(await readExport(page), readingSource, 'switching samples preserves edits')

  await diamond(handsTrack, 2500).click()
  await applyTime(3000)
  await diamond('表情', 2500).click()
  await applyTime(1280)
  const requestsBeforeGesture = toolsRequests.length
  await diamond(handsTrack, 0).click()
  await choice(handsTrack).selectOption('drink-mug')
  const gestureSource = await readExport(page, { copy: true })
  const gesture = timelineFrom(gestureSource)
  const first = gesture.cues.find(({ atMs }) => atMs === 0).frame
  const raised = gesture.cues.find(({ atMs }) => atMs === 1280).frame
  const cleared = gesture.cues.find(({ atMs }) => atMs === 3000).frame
  assert.equal(first.hands, null, 'the prop replaces the previous hand layout')
  assert.notEqual(first.object.layers[0].sourceX, raised.object.layers[0].sourceX)
  assert.equal(cleared.object, null)
  assert.deepEqual(cleared.hands.left, placedHand, 'the next hand key replaces the prop with the custom hand')
  await checkPropDownload(page, first.object.layers)

  const gestureGeometry = { object: first.object, hand: cleared.hands.left, durationMs: gesture.durationMs }
  await pressCenter(group(0))
  await observeGestureFrames(page, gestureGeometry, 'mug')
  await pressCenter(group(1280))
  await observeGestureFrames(page, gestureGeometry, 'raised')
  await pressCenter(group(2500))
  await observeGestureFrames(page, gestureGeometry, 'held')
  await pressCenter(group(3000))
  await observeGestureFrames(page, gestureGeometry, 'restored')
  assert.equal(toolsRequests.length, requestsBeforeGesture, 'gesture scrubbing reuses the base Host')
  await build.click()
  await waitForPlayback()
  const gestureArchive = await preview.getAttribute('data-preview-archive')
  const gestureToken = /^scene-studio-(.+)\.xsa$/.exec(gestureArchive ?? '')?.[1]
  assert.ok(gestureToken && gestureArchive !== archive, 'the gesture gets its own XSA')
  const gestureFrames = await observeGestureFrames(page, gestureGeometry)
  assert.ok(traces.some((line) => line.includes(`[scene-studio:${gestureToken}] started`)))
  assert.ok(traces.some((line) => line.includes(`[scene-studio:${gestureToken}] finished`)))

  assert.ok(await page.evaluate(() => document.documentElement.scrollWidth <= innerWidth), 'no page overflow')
  assert.deepEqual(errors, [], 'no unhandled page errors')
  if (artifacts) {
    await page.screenshot({ path: fileURLToPath(new URL(`${name}.png`, artifacts)), fullPage: true })
    await writeFile(new URL(`${name}-scene.ts`, artifacts), source)
    await writeFile(new URL(`${name}-gesture.ts`, artifacts), gestureSource)
    const screenshots = {
      ...frames,
      'scrub-book': bookFrame.book,
      'scrub-edited': editedFrame.edited,
      'scrub-point': pointFrame.point,
      ...Object.fromEntries(Object.entries(gestureFrames).map(([stage, png]) => [`gesture-${stage}`, png])),
    }
    for (const [stage, frame] of Object.entries(screenshots)) {
      await writeFile(new URL(`${name}-host-${stage}.png`, artifacts), Buffer.from(frame.split(',')[1], 'base64'))
    }
  }
  console.log(
    `${name} passed: custom hands, neck keys, TypeScript export, sample switching, asset ZIP, idle Host scrubbing, and WASM playback and release (${archive}, ${gestureArchive})`
  )
}

async function withExport(page, action) {
  await page.getByRole('button', { name: 'MOD 出力', exact: true }).click()
  const dialog = page.getByRole('dialog', { name: 'MOD コード', exact: true })
  try {
    return await action(dialog)
  } finally {
    await page.keyboard.press('Escape')
    await dialog.waitFor({ state: 'hidden' })
  }
}

async function checkDocument(context) {
  const page = await context.newPage()
  await page.goto(baseUrl)
  await page
    .getByRole('main')
    .getByRole('link', { name: /Scene Studio/ })
    .click()
  const button = (name) => page.getByRole('button', { name, exact: true })
  const group = (atMs) => button(`時刻グループ ${atMs} ms`)
  const time = page.getByRole('spinbutton', { name: '時刻（ms）', exact: true })
  const name = page.getByRole('textbox', { name: 'シーン名', exact: true })
  const dialog = page.getByRole('dialog', { name: '下書き', exact: true })
  const openDrafts = () => button('下書き').click()
  const draftName = 'タイムライン復元テスト'

  await group(2000).click()
  await time.fill('2500')
  await group(4000).click()
  assert.equal(await group(2000).count(), 0)
  assert.equal(await group(2500).count(), 1, 'selecting another key commits the valid pending time')
  assert.equal(await group(4000).getAttribute('aria-pressed'), 'true')

  await button('元に戻す').click()
  assert.equal(await group(2000).getAttribute('aria-pressed'), 'true', 'undo restores the old key and selection')
  assert.equal(await group(2500).count(), 0)
  await button('やり直す').click()
  assert.equal(await group(2500).count(), 1, 'redo reapplies the key move')

  await group(2500).click()
  await time.fill('4000')
  await group(0).click()
  assert.equal(await group(2500).getAttribute('aria-pressed'), 'true', 'a collision keeps the key selected')
  assert.ok(await button('MOD 出力').isDisabled(), 'invalid pending edits cannot be exported')
  await button('入力を取り消す').click()
  assert.equal(await time.inputValue(), '2500')

  await name.fill(draftName)
  await openDrafts()
  await dialog.getByRole('button', { name: '下書きを保存', exact: true }).click()
  await dialog.getByText('下書き保存済み', { exact: true }).waitFor()
  await page.reload()
  await group(2000).waitFor()
  assert.notEqual(await name.inputValue(), draftName, 'reload waits for an explicit restore')
  await openDrafts()
  await dialog.getByRole('button', { name: '下書きを復元', exact: true }).click()
  await dialog.waitFor({ state: 'hidden' })
  assert.equal(await name.inputValue(), draftName)
  assert.equal(await group(2500).getAttribute('aria-pressed'), 'true', 'restoration restores the key and selection')
  assert.equal(await time.inputValue(), '2500')
  console.log('Timeline document: pending selection, undo/redo, collision and explicit draft restoration verified')
}

function readExport(page, { copy = false } = {}) {
  return withExport(page, async (dialog) => {
    const source = await dialog.getByRole('textbox', { name: 'MOD コード', exact: true }).inputValue()
    if (copy) {
      await page.evaluate(() => delete window.copiedSceneSource)
      await dialog.getByRole('button', { name: 'コードをコピー', exact: true }).click()
      await page.waitForFunction(() => typeof window.copiedSceneSource === 'string')
      assert.equal(await page.evaluate(() => window.copiedSceneSource), source)
    }
    return source
  })
}

function timelineFrom(source) {
  // The export can refer to shared sprite constants. Evaluate its data without running MOD setup.
  const program = stripTypeScriptTypes(source)
    .replace("import { defineMod } from 'mod-kit'", '')
    .replace('export default defineMod', 'defineMod')
  const json = runInNewContext(`${program}\nJSON.stringify(timeline)`, { defineMod() {} }, { timeout: 1_000 })
  return JSON.parse(json)
}

function posesMatch(actual, expected) {
  return Math.abs(actual?.yaw - expected.yaw) < 0.00001 && Math.abs(actual?.pitch - expected.pitch) < 0.00001
}

function waitForNeckDriver(page, pose) {
  return page.waitForEvent('console', {
    predicate(message) {
      const driver = /\[WasmDriver\] applyRotation y=(\S+) p=(\S+)/.exec(message.text())
      return driver && posesMatch({ yaw: Number(driver[1]), pitch: Number(driver[2]) }, pose)
    },
    timeout: 35_000,
  })
}

async function checkPropDownload(page, layers) {
  const download = await withExport(page, async (dialog) => {
    const pending = page.waitForEvent('download')
    await dialog.getByRole('link', { name: '小道具のマスク素材をダウンロード' }).click()
    return pending
  })
  assert.equal(download.suggestedFilename(), 'hand-props.zip')
  const entries = unzipSync(await readFile(await download.path()))
  const manifest = JSON.parse(strFromU8(entries['manifest.json']))
  assert.equal(manifest.modules.mod, './mod')
  const textures = layers.map(({ texture }) => `assets/${texture}`)
  const resources = manifest.resources['*-mask'].map((name) => `${name.slice(2)}.png`)
  assert.equal(new Set(resources).size, 5)
  assert.deepEqual([...new Set(textures)].sort(), resources.sort())
  assert.deepEqual(Object.keys(entries).sort(), [...resources, 'manifest.json'].sort())
  for (const name of textures) {
    const asset = new URL(`../../firmware/host/platforms/wasm/hand-props/${name.split('/').at(-1)}`, import.meta.url)
    assert.deepEqual(Buffer.from(entries[name]), await readFile(asset))
  }
}

async function observeSampleFrame(page, sample) {
  await page.waitForFunction((sample) => {
    const canvas = document.querySelector('[data-preview-status="idle"] canvas[aria-hidden="true"]')
    if (!canvas || canvas.width !== 320 || canvas.height !== 240) return false
    const rect = sample === 'scene' ? [237, 117, 18, 20] : [0, 0, 72, 64]
    const pixels = canvas.getContext('2d').getImageData(...rect).data
    let count = 0
    for (let i = 0; i < pixels.length; i += 4) {
      const [r, g, b] = pixels.subarray(i, i + 3)
      const visible = sample === 'scene' ? r > 200 && g > 80 && g < 150 && b < 30 : r > 180 && b > g + 20 && b > 120
      if (visible && pixels[i + 3] > 200) count += 1
    }
    return count > 180
  }, sample)
}

async function observeGestureFrames(page, { object, hand, durationMs }, idleStage) {
  const { x: handX, y: handY } = hand.pose.position
  const rect = [object.x, object.y, object.width, object.height]
  try {
    const result = await page.waitForFunction(
      ({ rect, handX, handY, durationMs, idleStage, keepPng }) => {
        const host = document.querySelector('[data-scene-preview]')
        const canvas = host?.querySelector('canvas[aria-hidden="true"]')
        if (!canvas || canvas.width !== 320 || canvas.height !== 240) return false
        const context = canvas.getContext('2d')
        const mug = context.getImageData(...rect).data
        let teal = 0
        let sumY = 0
        for (let i = 0; i < mug.length; i += 4) {
          const [r, g, b] = mug.subarray(i, i + 3)
          if (g > 95 && g - r > 45 && b - r > 35 && mug[i + 3] > 200) {
            teal += 1
            sumY += Math.floor(i / (4 * rect[2]))
          }
        }
        const hand = context.getImageData(handX - 23, handY - 23, 46, 46).data
        let white = 0
        for (let i = 0; i < hand.length; i += 4) {
          if (hand[i] > 175 && hand[i + 1] > 175 && hand[i + 2] > 175 && hand[i + 3] > 200) white += 1
        }
        // Track the tinted mug layers as the cup moves upward and then returns to the held frame.
        const y = sumY / (teal * rect[3])
        const playhead = document.querySelector('.scene-studio-playback-head')
        const atMs = (parseFloat(playhead?.style.left) / 100) * durationMs
        const appears = {
          mug: teal > 1300 && y > 0.69 && white < 20,
          raised: teal > 1300 && y < 0.42 && white < 20,
          held: teal > 1300 && y > 0.55 && y < 0.68 && white < 20 && (idleStage || atMs > 2400),
          restored: teal < 10 && white > 80,
          released: teal < 10 && white < 20 && host.dataset.previewStatus === 'finished',
        }
        if (idleStage) return host.dataset.previewStatus === 'idle' && appears[idleStage]
        const frames = (window.sceneStudioGestureFrames ??= {})
        for (const [stage, visible] of Object.entries(appears)) {
          if (visible && !(stage in frames)) frames[stage] = keepPng ? canvas.toDataURL() : ''
        }
        return Object.keys(frames).length === Object.keys(appears).length && frames
      },
      { rect, handX, handY, durationMs, idleStage, keepPng: Boolean(artifacts) },
      { polling: 40, timeout: 15_000 }
    )
    return result.jsonValue()
  } catch (error) {
    if (idleStage) throw new Error(`Idle Host canvas did not show the gesture frame: ${idleStage}`, { cause: error })
    const stages = await page.evaluate(() => Object.keys(window.sceneStudioGestureFrames ?? {}))
    throw new Error(`Host gesture observations did not complete. Observed: ${stages.join(', ')}`, { cause: error })
  }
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
    placedLeft: around(cues[1].frame.hands.left, 76),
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
          let minY = Infinity
          let maxY = -Infinity
          for (let row = y; row < y + height; row += 1) {
            for (let col = x; col < x + width; col += 1) {
              const i = (row * canvas.width + col) * 4
              if (pixels[i + 3] > 200 && predicate(pixels[i], pixels[i + 1], pixels[i + 2])) {
                count += 1
                sumX += col
                minX = Math.min(minX, col)
                maxX = Math.max(maxX, col)
                minY = Math.min(minY, row)
                maxY = Math.max(maxY, row)
              }
            }
          }
          return {
            count,
            skew: count ? sumX / count - (minX + maxX) / 2 : 0,
            width: maxX - minX + 1,
            height: maxY - minY + 1,
          }
        }
        const light = (r, g, b) => r > 175 && g > 175 && b > 175
        const book = measure('book', (r, g, b) => r > 145 && r - g > 42 && g - b > 25).count
        const effect = measure('effect', (r, g, b) => r > 45 && g > 28 && g - b > 12 && r - b > 20).count
        const leftEye = measure('leftEye', light)
        const rightEye = measure('rightEye', light)
        const placedLeft = measure('placedLeft', light)
        const openRight = measure('openRight', light).count
        const point = measure('point', light).count
        const holdingLeft = measure('holdingLeft', light).count
        const holdingRight = measure('holdingRight', light).count
        const brightEyes = leftEye.count > 90 && rightEye.count > 90
        // SAD clips the outer upper parts, shifting the bright pixels inward.
        const slantedEyes = brightEyes && leftEye.skew - rightEye.skew > 0.4
        // The right-facing atlas frame is wider than it is tall.
        const customHands = book < 10 && placedLeft.count > 80 && placedLeft.width > placedLeft.height && openRight > 80
        const pointing = book < 10 && placedLeft.count < 20 && point > 80
        const appears = {
          book: book > 700 && holdingLeft > 80 && holdingRight > 80 && effect < 10 && brightEyes,
          edited: customHands && slantedEyes,
          idea: pointing && effect > 30,
          released:
            host.dataset.previewStatus === 'finished' &&
            book < 10 &&
            effect < 10 &&
            placedLeft.count < 20 &&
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
