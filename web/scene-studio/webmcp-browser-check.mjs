import assert from 'node:assert/strict'
import { existsSync } from 'node:fs'
import { stripTypeScriptTypes } from 'node:module'
import { join } from 'node:path'
import { runInNewContext } from 'node:vm'
import { chromium } from 'playwright-core'
import { Emotion } from '../../firmware/host/modules/ui/state/face-state.ts'
import { resolveChromium } from '../test-preview-server.mjs'

const baseUrl = process.env.STACKCHAN_SCENE_TEST_URL
if (!baseUrl) throw new Error('Set STACKCHAN_SCENE_TEST_URL to the local Vite home page URL')

const windowsChrome = join(process.env.ProgramFiles ?? 'C:/Program Files', 'Google/Chrome/Application/chrome.exe')
const executablePath =
  !process.env.CHROMIUM_PATH && process.platform === 'win32' && existsSync(windowsChrome)
    ? windowsChrome
    : resolveChromium()
const browser = await chromium.launch({ executablePath, headless: true, args: ['--enable-features=WebMCP'] })
const toolNames = ['describe', 'read', 'edit', 'seek', 'play', 'stop', 'export'].map(
  (name) => 'stackchan_scene_' + name
)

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
  const page = await context.newPage()
  const traces = []
  const toolsWasm = []
  page.on('console', (message) => traces.push(message.text()))
  page.on('response', (response) => {
    if (/\/tools(?:-[^/]+)?\.wasm$/.test(new URL(response.url()).pathname)) toolsWasm.push(response)
  })
  const nativeTools = (frame) =>
    frame.evaluate(async () => (await document.modelContext?.getTools())?.map(({ name }) => name) ?? [])
  const onlyScene = (names) => names.filter((name) => name.startsWith('stackchan_scene_')).sort()
  const noSceneTools = async (frame) => assert.deepEqual(onlyScene(await nativeTools(frame)), [])
  const call = (action, input = {}) =>
    page.evaluate(
      async ({ name, input }) => {
        const api = document.modelContext
        const tool = (await api.getTools()).find((entry) => entry.name === name)
        if (!tool) throw new Error('Tool is not registered: ' + name)
        const value = await api.executeTool(tool, input)
        return typeof value === 'string' ? JSON.parse(value) : value
      },
      { name: 'stackchan_scene_' + action, input }
    )

  assert.ok((await page.goto(baseUrl))?.ok(), 'web home is available')
  await noSceneTools(page)
  const main = page.getByRole('main')
  await main.getByRole('link', { name: /Scene Studio/ }).click()
  await main.getByRole('heading', { name: 'Scene Studio', exact: true }).waitFor()
  assert.match(
    await page.evaluate(() => String(document.modelContext?.registerTool)),
    /\[native code\]/,
    'Chrome native WebMCP is required'
  )
  await page.waitForFunction(async (names) => {
    const tools = await document.modelContext.getTools()
    return names.every((name) => tools.some((tool) => tool.name === name))
  }, toolNames)
  assert.deepEqual(onlyScene(await nativeTools(page)), [...toolNames].sort())
  const studioUrl = page.url()
  const before = await call('read')
  const { revision, catalogue } = await call('describe')
  assert.equal(revision, before.revision)
  assert.ok(catalogue && Object.keys(catalogue).length, 'the tool describes supported Scene values')
  assert.equal(before.pending, false)
  assert.equal(before.draft.durationMs, 6000)
  assert.deepEqual(
    before.draft.cues.map(({ atMs }) => atMs),
    [0, 2000, 4000]
  )

  const operations = [
    ...['expression', 'hands', 'effect'].map((track) => ({ kind: 'move', track, fromMs: 2000, toMs: 2500 })),
    { kind: 'set', track: 'expression', atMs: 2500, value: 'SAD' },
    { kind: 'set', track: 'hands', atMs: 2500, value: 'point' },
    { kind: 'set', track: 'effect', atMs: 2500, value: 'idea' },
    // Hold the edited expression so a busy browser still has time to observe its pixels.
    { kind: 'remove', track: 'expression', atMs: 4000 },
  ]
  const edited = await call('edit', { expectedRevision: revision, operations })
  assert.notEqual(edited.revision, revision)
  assert.deepEqual(
    edited.draft.cues.map(({ atMs }) => atMs),
    [0, 2500, 4000]
  )
  const changedKey = { atMs: 2500, expression: 'SAD', hands: 'point', effect: 'idea' }
  assert.deepEqual(edited.draft.cues[1], changedKey)
  assert.equal(edited.draft.cues[2].expression, undefined)
  const button = (label) => main.getByRole('button', { name: label, exact: true })
  const group = (atMs) => button('時刻グループ ' + atMs + ' ms')
  await group(2500).waitFor()
  assert.equal(await group(2000).count(), 0)

  await assert.rejects(
    call('edit', { expectedRevision: before.revision, operations: [{ kind: 'resize', durationMs: 7000 }] })
  )
  await assert.rejects(
    call('edit', {
      expectedRevision: edited.revision,
      operations: [
        { kind: 'rename', name: 'Must not be committed' },
        { kind: 'move', track: 'hands', fromMs: 2500, toMs: 4000 },
      ],
    })
  )
  const afterRejections = await call('read')
  assert.equal(afterRejections.revision, edited.revision)
  assert.equal(afterRejections.name, edited.name)
  assert.deepEqual(afterRejections.draft, edited.draft)

  await button('元に戻す').click()
  await group(2000).waitFor()
  const undone = await call('read')
  assert.deepEqual(undone.draft, before.draft, 'one Undo reverses the whole batch')
  assert.notEqual(undone.revision, edited.revision)
  await button('やり直す').click()
  await group(2500).waitFor()
  const redone = await call('read')
  assert.deepEqual(redone.draft, edited.draft)
  assert.notEqual(redone.revision, edited.revision, 'Undo and Redo issue fresh revisions')

  const builderRequestsBeforeSeek = toolsWasm.length
  for (const [atMs, stage] of [
    [2499, 'book'],
    [2500, 'edited-start'],
  ]) {
    assert.equal((await call('seek', { atMs })).atMs, atMs)
    const current = await call('read')
    assert.equal(current.cursorMs, atMs)
    assert.equal(current.revision, redone.revision, 'seek does not change the document revision')
    assert.equal(await main.getByRole('slider', { name: '編集カーソル' }).inputValue(), String(atMs))
    await observeFrame(page, stage, 'idle', 35_000)
  }
  assert.equal(toolsWasm.length, builderRequestsBeforeSeek, 'seek uses the base Host without compiling a MOD')

  const exported = await call('export')
  assert.equal(exported.revision, redone.revision)
  await button('MOD 出力').click()
  const dialog = page.getByRole('dialog', { name: 'MOD コード' })
  assert.equal(await dialog.getByRole('textbox', { name: 'MOD コード' }).inputValue(), exported.source)
  await page.keyboard.press('Escape')
  await dialog.waitFor({ state: 'hidden' })
  const key = readExportedTimeline(exported.source).cues.find(({ atMs }) => atMs === 2500)
  assert.equal(key.frame.expression, Emotion.SAD)
  assert.equal(key.frame.effect, 'idea')
  assert.equal(key.frame.object, null)
  assert.equal(key.frame.hands.right.shape, 'point')

  const preview = main.locator('[data-scene-preview]')
  async function waitForPhase(phase) {
    await preview.and(page.locator('[data-preview-status="' + phase + '"], [data-preview-status="error"]')).waitFor({
      timeout: 35_000,
    })
    assert.equal(await preview.getAttribute('data-preview-status'), phase, await preview.innerText())
    const { preview: status } = await call('read')
    assert.equal(status.phase, phase)
    return status
  }

  let lastArchive
  async function play() {
    assert.equal((await call('play')).accepted, true)
    const { archiveName } = await waitForPhase('playing')
    const token = /^scene-studio-(.+)\.xsa$/.exec(archiveName ?? '')?.[1]
    assert.ok(token, 'play reports the current installed XSA')
    assert.equal(await preview.getAttribute('data-preview-archive'), archiveName)
    assert.notEqual(archiveName, lastArchive, 'each run is tied to a new archive')
    lastArchive = archiveName
    assert.ok(
      traces.some((line) => line.includes('[scene-studio:' + token + '] started')),
      'Host started this XSA'
    )
    return token
  }

  await play()
  await observeFrame(page, 'book', 'playing', 5_000)
  await observeFrame(page, 'edited', 'playing', 5_000)
  assert.ok(
    toolsWasm.some((response) => response.ok()),
    'the browser fetched the WASM MOD compiler'
  )
  assert.equal((await call('stop')).accepted, true)
  const stopped = await waitForPhase('idle')
  assert.equal(stopped.archiveName, undefined)
  assert.equal(await preview.getAttribute('data-preview-archive'), null)
  assert.equal((await call('read')).cursorMs, 2500, 'play and stop leave the editing cursor alone')

  if (name === 'desktop') {
    const token = await play()
    await waitForPhase('finished')
    await observeFrame(page, 'released', 'finished', 5_000)
    assert.ok(
      traces.some((line) => line.includes('[scene-studio:' + token + '] finished')),
      'Host finished this XSA'
    )

    const finished = await call('read')
    const resized = await call('edit', {
      expectedRevision: finished.revision,
      operations: [{ kind: 'resize', durationMs: 7000 }],
    })
    assert.equal(resized.draft.durationMs, 7000)
    assert.equal(resized.preview.phase, 'idle', 'an edited timeline must not report the finished run')
    assert.equal(resized.preview.positionMs, null)
    assert.equal(resized.preview.archiveName, undefined)
    await waitForPhase('idle')

    // A Scene link that depends on a missing Blockly transfer does not mount the editor.
    const missing = await context.newPage()
    const missingUrl = new URL(studioUrl)
    missingUrl.searchParams.set('scene', 'edit')
    await missing.goto(missingUrl.href)
    await missing.getByRole('alert').filter({ hasText: 'シーンを開けませんでした' }).waitFor()
    await noSceneTools(missing)
    await missing.close()
  }

  await page.goto(baseUrl)
  await noSceneTools(page)
  console.log(
    name +
      ' · Chrome ' +
      browser.version() +
      ': native edits, rejection, Undo, seek, export, XSA execution and stop verified'
  )
}

function readExportedTimeline(source) {
  const program = stripTypeScriptTypes(source)
    .replace("import { defineMod } from 'mod-kit'", '')
    .replace('export default defineMod', 'defineMod')
  return JSON.parse(runInNewContext(program + '\nJSON.stringify(timeline)', { defineMod() {} }, { timeout: 1_000 }))
}

async function observeFrame(page, stage, phase, timeout) {
  const observe = ({ stage, phase, debug }) => {
    const preview = document.querySelector('[data-scene-preview]')
    const canvas = preview?.querySelector('canvas[aria-hidden="true"]')
    if (debug && (preview?.dataset.previewStatus !== phase || !canvas))
      return { phase: preview?.dataset.previewStatus, message: preview?.innerText, canvas: Boolean(canvas) }
    if (preview?.dataset.previewStatus !== phase || canvas?.width !== 320 || canvas.height !== 240) return false
    const context = canvas.getContext('2d')
    function measure(rect, matches) {
      const [x, y, width, height] = rect
      const { data } = context.getImageData(x, y, width, height)
      let count = 0
      let sumX = 0
      let minX = width
      let maxX = -1
      for (let i = 0; i < data.length; i += 4) {
        if (data[i + 3] <= 200 || !matches(data[i], data[i + 1], data[i + 2])) continue
        const px = (i / 4) % width
        count++
        sumX += px
        minX = Math.min(minX, px)
        maxX = Math.max(maxX, px)
      }
      return { count, skew: count ? sumX / count - (minX + maxX) / 2 : 0 }
    }
    const white = (r, g, b) => r > 175 && g > 175 && b > 175
    const book = measure([140, 183, 40, 20], (r, g, b) => r > 145 && r - g > 42 && g - b > 25).count
    const idea = measure([16, 0, 56, 64], (r, g, b) => r > 45 && g > 28 && g - b > 12 && r - b > 20).count
    const pointing = measure([255, 99, 40, 40], white).count
    const left = measure([77, 76, 26, 37], white)
    const right = measure([217, 76, 26, 37], white)
    const face = left.count > 90 && right.count > 90
    if (debug) return { face, book, idea, pointing, eyeSkew: left.skew - right.skew }
    // SAD clips the upper outer parts of the eyes, shifting their bright pixels inward.
    if (stage === 'book') return face && book > 700 && idea < 10 && pointing < 20
    if (stage === 'edited-start' || stage === 'edited') {
      // At the exact key boundary the effect begins its animation before any colored pixels appear.
      return (
        face && left.skew - right.skew > 0.4 && book < 10 && pointing > 80 && (stage === 'edited-start' || idea > 30)
      )
    }
    return face && book < 10 && idea < 10 && pointing < 20
  }
  try {
    await page.waitForFunction(observe, { stage, phase }, { polling: 40, timeout })
  } catch (cause) {
    const observed = await page.evaluate(observe, { stage, phase, debug: true })
    throw new Error('Host did not render the ' + stage + ' frame during ' + phase + ': ' + JSON.stringify(observed), {
      cause,
    })
  }
}
