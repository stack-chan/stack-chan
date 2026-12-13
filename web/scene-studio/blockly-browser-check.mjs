import assert from 'node:assert/strict'
import { readFile } from 'node:fs/promises'
import { chromium } from 'playwright-core'
import { isXsArchive } from '../editor/mod-builder.mjs'
import { resolveChromium } from '../test-preview-server.mjs'

const baseUrl = process.env.STACKCHAN_SCENE_TEST_URL
if (!baseUrl) throw new Error('Set STACKCHAN_SCENE_TEST_URL to the local Vite home page URL')

const browser = await chromium.launch({ executablePath: resolveChromium(), headless: true })
const contextOptions = { locale: 'ja-JP', viewport: { width: 1366, height: 900 } }
try {
  const context = await browser.newContext(contextOptions)
  const page = await context.newPage()
  page.setDefaultTimeout(15_000)
  const errors = []
  page.on('pageerror', (error) => errors.push(error.message))
  const originalName = '本を読む'
  const editedName = '読書のあとにハート'
  const secondName = '追加のシーン'

  const home = await page.goto(baseUrl)
  assert.ok(home?.ok(), 'web home is available')
  const studioLink = page.getByRole('main').getByRole('link', { name: /Scene Studio/ })
  const studioUrl = new URL(await studioLink.getAttribute('href'), page.url()).href
  await studioLink.click()
  await sendScene(page, originalName)
  await sceneRow(page, originalName).waitFor()
  const originalFile = await exportProject(page)
  const original = JSON.parse(originalFile)
  const topLevelBlocks = original.workspace.blocks.blocks
  assert.equal(topLevelBlocks.length, 1, 'the fresh workspace has one connected startup stack')
  const [start] = topLevelBlocks
  assert.equal(start.type, 'stackchan_on_start')
  assert.ok(start.id, 'the startup block has a persisted ID')
  const play = start.inputs.DO.block
  assert.equal(play.type, 'stackchan_play_named_scene')
  assert.ok(play.id, 'the play block has a persisted ID')
  assert.notEqual(play.id, start.id)
  const sceneId = play.fields.SCENE_ID
  assert.ok(sceneId, 'the connected play block points to a scene ID')
  assert.deepEqual(
    original.scenes.map(({ id, name }) => ({ id, name })),
    [{ id: sceneId, name: originalName }]
  )

  await buildAndWatch(page, 'idea')

  await button(page, `${originalName}をシーンスタジオで編集`).click()
  await page.getByRole('heading', { name: 'Scene Studio', exact: true }).waitFor()
  const name = page.getByRole('textbox', { name: 'シーン名', exact: true })
  assert.equal(await name.inputValue(), originalName)
  await name.fill(editedName)
  await button(page, 'エフェクト・4000 ms').click()
  const effect = page.getByRole('combobox', { name: 'エフェクト', exact: true })
  assert.equal(await effect.inputValue(), 'idea')
  await effect.selectOption('heart')
  await button(page, 'シーンを更新').click()
  await sceneRow(page, editedName).waitFor()
  await page.reload()
  await sceneRow(page, editedName).waitFor()
  const editedFile = await exportProject(page)
  const edited = JSON.parse(editedFile)
  assert.equal(edited.id, original.id, 'the edit returns to the same project')
  assert.deepEqual(edited.workspace, original.workspace, 'the edit preserves block identities and connections')
  assert.deepEqual(
    edited.scenes.map(({ id, name }) => ({ id, name })),
    [{ id: sceneId, name: editedName }]
  )
  await buildAndWatch(page, 'heart')

  const editorUrl = page.url()
  await page.goto(studioUrl)
  await sendScene(page, secondName)
  await sceneRow(page, secondName).waitFor()
  const withSecondScene = JSON.parse(await exportProject(page))
  assert.equal(withSecondScene.id, original.id, 'a second transfer reuses the existing project')
  assert.deepEqual(withSecondScene.workspace, edited.workspace, 'receiving another scene preserves the workspace')
  assert.equal(withSecondScene.scenes.length, 2)
  assert.deepEqual(
    withSecondScene.scenes.find(({ id }) => id === sceneId),
    edited.scenes[0]
  )
  assert.ok(withSecondScene.scenes.some(({ id, name }) => id !== sceneId && name === secondName))
  assert.deepEqual(errors, [], 'no browser errors during the round trip')
  await context.close()

  const importContext = await browser.newContext(contextOptions)
  const importPage = await importContext.newPage()
  await importPage.goto(editorUrl)
  const choosingFile = importPage.waitForEvent('filechooser')
  await projectMenuItem(importPage, 'プロジェクトを読み込む')
  await (
    await choosingFile
  ).setFiles({
    name: 'roundtrip.stackchan-blocks.json',
    mimeType: 'application/json',
    buffer: editedFile,
  })
  await sceneRow(importPage, editedName).waitFor()
  const imported = JSON.parse(await exportProject(importPage))
  assert.equal(imported.id, edited.id)
  assert.deepEqual(imported.workspace, edited.workspace)
  assert.deepEqual(imported.scenes, edited.scenes)
  await importContext.close()
  console.log('Scene Studio → Blockly → Studio → Blockly: IDs, XSA playback, and project export/import verified')
} finally {
  await browser.close()
}

function button(page, name) {
  return page.getByRole('button', { name, exact: true })
}

function sceneRow(page, name) {
  return page.getByRole('listitem').filter({ has: page.getByText(name, { exact: true }) })
}

async function sendScene(page, name) {
  await page.getByRole('textbox', { name: 'シーン名', exact: true }).fill(name)
  await button(page, 'ブロックエディターに送る').click()
  await page.waitForURL(/\/editor\/(?:[?#]|$)/)
  await page.getByRole('application', { name: 'Blocklyワークスペース', exact: true }).waitFor()
}

async function projectMenuItem(page, name) {
  await button(page, 'プロジェクト操作').click()
  await page.getByRole('menuitem', { name, exact: true }).click()
}

async function exportProject(page) {
  const pending = page.waitForEvent('download')
  await projectMenuItem(page, 'ファイルとして書き出す')
  return readFile(await (await pending).path())
}

async function buildAndWatch(page, effect) {
  const compiler = page.waitForResponse((response) => {
    return response.ok() && /\/tools(?:-[^/]+)?\.wasm$/.test(new URL(response.url()).pathname)
  })
  await button(page, 'ビルド').click()
  const wasm = await (await compiler).body()
  assert.deepEqual([...wasm.subarray(0, 4)], [0, 97, 115, 109], 'a real WASM compiler was loaded')
  await page.getByText('ビルドに成功しました', { exact: true }).waitFor({ timeout: 35_000 })
  const pendingArchive = page.waitForEvent('download')
  await button(page, 'ダウンロード').click()
  assert.ok(isXsArchive(await readFile(await (await pendingArchive).path())), 'Blockly built an XS archive')

  await button(page, 'シミュレーターで実行').click()
  await observeHostScene(page, effect)
  await button(page, '閉じる').click()
  await page.getByRole('dialog', { name: 'シミュレーター', exact: true }).waitFor({ state: 'hidden' })
}

async function observeHostScene(page, effect) {
  const simulator = page.getByTestId('project-simulator')
  const canvas = simulator.locator('canvas[aria-hidden="true"]')
  await canvas.waitFor({ state: 'attached' })
  const result = await page
    .waitForFunction(
      (effect) => {
        const screen = document.querySelector('[data-testid="project-simulator"] canvas[aria-hidden="true"]')
        if (!screen) return false
        const frames = (screen.observedSceneFrames ??= { book: false, finalCue: false, released: false })
        const canvas2d = screen.getContext('2d')
        const count = (rect, matches) => {
          const pixels = canvas2d.getImageData(...rect).data
          let total = 0
          for (let i = 0; i < pixels.length; i += 4) {
            if (pixels[i + 3] > 200 && matches(pixels[i], pixels[i + 1], pixels[i + 2])) total += 1
          }
          return total
        }
        const book = count([140, 183, 40, 20], (r, g, b) => r > 145 && r - g > 42 && g - b > 25)
        const light = (r, g, b) => r > 175 && g > 175 && b > 175
        const eyes = count([77, 76, 26, 37], light)
        const pointingHand = count([255, 99, 40, 40], light)
        const pink = count([0, 0, 72, 64], (r, g, b) => r > 180 && b > g + 20 && b > 120)
        const yellow = count([16, 0, 56, 64], (r, g, b) => r > 45 && g > 28 && g - b > 12 && r - b > 20)

        // Observe in sequence: the book prop, the final pose and effect, then the neutral Host.
        if (book > 700 && eyes > 90) frames.book = true
        if (frames.book && book < 10 && pointingHand > 80 && (effect === 'heart' ? pink > 180 : yellow > 30)) {
          frames.finalCue = true
        }
        if (frames.finalCue && eyes > 90 && pointingHand < 20 && pink < 10 && yellow < 10) frames.released = true
        return frames.released && frames
      },
      effect,
      { polling: 40, timeout: 30_000 }
    )
    .catch(async (error) => {
      const observed = await canvas.evaluate((screen) => screen.observedSceneFrames)
      const status = await simulator.getByRole('status').allTextContents()
      throw new Error(
        `Host did not finish the ${effect} scene. Frames: ${JSON.stringify(observed)}. Simulator: ${status.join(' / ')}`,
        {
          cause: error,
        }
      )
    })
  assert.deepEqual(await result.jsonValue(), { book: true, finalCue: true, released: true })
}
