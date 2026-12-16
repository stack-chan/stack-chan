import assert from 'node:assert/strict'
import { existsSync } from 'node:fs'
import { basename, join } from 'node:path'
import { setTimeout as delay } from 'node:timers/promises'
import { fileURLToPath } from 'node:url'
import { chromium } from 'playwright-core'
import { createServer } from 'vite'
import { resolveChromium } from '../test-preview-server.mjs'
import { createVisualProject } from './project-format.mjs'

async function waitUntil(check, message) {
  const deadline = Date.now() + 15_000
  while (!(await check())) {
    if (Date.now() >= deadline) throw new Error(message)
    await delay(100)
  }
}

const webRoot = fileURLToPath(new URL('../', import.meta.url))
const windowsChrome = join(
  process.env.ProgramFiles ?? 'C:/Program Files',
  'Google',
  'Chrome',
  'Application',
  'chrome.exe'
)
const executablePath =
  !process.env.CHROMIUM_PATH && process.platform === 'win32' && existsSync(windowsChrome)
    ? windowsChrome
    : resolveChromium()
const server = await createServer({ root: webRoot, server: { host: '127.0.0.1', port: 0 } })
let browser
try {
  await server.listen()
  const origin = new URL(server.resolvedUrls.local[0]).origin
  browser = await chromium.launch({ executablePath, headless: true, args: ['--enable-features=WebMCP'] })
  const page = await browser.newPage({ locale: 'ja-JP' })
  await page.route('**/*', (route) => {
    const url = new URL(route.request().url())
    if (url.origin === origin) return route.continue()
    if (url.origin === 'https://static.blockly.com' && /^\/media\/[\w-]+\.\w+$/.test(url.pathname)) {
      return route.fulfill({ path: join(webRoot, 'node_modules/blockly/media', basename(url.pathname)) })
    }
    return route.abort()
  })
  await page.goto(new URL('/editor/', origin).href)
  const call = (name, input) =>
    page.evaluate(
      async ({ name, input }) => {
        const api = document.modelContext
        const tool = (await api.getTools()).find((entry) => entry.name === name)
        if (!tool) throw new Error(`Tool is not registered: ${name}`)
        const value = await api.executeTool(tool, input)
        return typeof value === 'string' ? JSON.parse(value) : value
      },
      { name, input }
    )

  const describe = 'stackchan_blockly_describe_blocks'
  const append = 'stackchan_blockly_append_blocks'
  const readWorkspace = 'stackchan_blockly_read_workspace'
  const editBlocks = 'stackchan_blockly_edit_blocks'
  const roots = page.locator('.blocklySvg > .blocklyWorkspace > .blocklyBlockCanvas > g[data-id]')
  const readRoots = () =>
    roots.evaluateAll((nodes) =>
      nodes
        .map((node) => ({
          id: node.getAttribute('data-id'),
          text: Array.from(node.querySelectorAll('text'), (label) => label.textContent.replaceAll('\u00a0', ' '))
            .sort()
            .join(' '),
        }))
        .sort((a, b) => a.id.localeCompare(b.id))
    )
  const code = page.locator('[role="tabpanel"] pre code')
  const message = 'WebMCP button C at noon'
  const waitForTools = () =>
    waitUntil(
      () =>
        page.evaluate(
          async (names) => {
            const tools = await document.modelContext?.getTools()
            return names.every((name) => tools?.some((tool) => tool.name === name))
          },
          [describe, append, readWorkspace, editBlocks]
        ),
      'Native Blockly tools did not register'
    )
  await waitForTools()
  const { types, revision } = await call(describe, {})
  for (const type of ['stackchan_on_button', 'stackchan_set_emotion', 'stackchan_show_balloon', 'text']) {
    assert.ok(types.includes(type), `Missing toolbox type ${type}`)
  }
  const button = await call(describe, { type: 'stackchan_on_button' })
  assert.ok(button.fields.find((field) => field.name === 'BUTTON').options.includes('c'))
  assert.ok(button.inputs.some((input) => input.name === 'DO'))

  const before = await readRoots()
  assert.ok(before.length > 0, 'The editor must load its initial program before this test appends to it')
  const edit = {
    expectedRevision: revision,
    blocks: [
      { id: 'event', type: 'stackchan_on_button', fields: { BUTTON: 'c' }, inputs: { DO: 'face' } },
      { id: 'face', type: 'stackchan_set_emotion', fields: { EMOTION: 'SAD' }, next: 'balloon' },
      { id: 'balloon', type: 'stackchan_show_balloon', inputs: { TEXT: 'caption' } },
      { id: 'caption', type: 'text', fields: { TEXT: message } },
    ],
  }
  const result = await call(append, edit)
  assert.notEqual(result.revision, revision)
  await code.filter({ hasText: message }).waitFor()
  const source = await code.textContent()
  assert.match(
    source,
    /onButton\(robot, 'c',[\s\S]*?setEmotion\(Emotion\.SAD\)[\s\S]*?showBalloon\(String\(['"]WebMCP button C at noon['"]\)\)/
  )
  const after = await readRoots()
  assert.deepEqual(
    after.filter((root) => !root.text.includes(message)),
    before
  )
  assert.equal(after.length, before.length + 1)
  await assert.rejects(call(append, edit))
  const current = await call(describe, {})
  assert.equal(current.revision, result.revision)
  await assert.rejects(
    call(append, {
      expectedRevision: current.revision,
      blocks: [
        { id: 'invalid', type: 'stackchan_show_balloon', inputs: { TEXT: 'statement' } },
        { id: 'statement', type: 'stackchan_set_emotion' },
      ],
    })
  )
  assert.deepEqual(await readRoots(), after)
  assert.equal(await code.textContent(), source)

  async function reloadSaved(text) {
    await waitUntil(
      () =>
        page.evaluate(async (marker) => {
          const { createProjectStorage } = await import('/editor/project-storage.mjs')
          const state = await createProjectStorage().loadState()
          return JSON.stringify(state?.currentProject?.workspace ?? {}).includes(marker)
        }, text),
      'Blockly edit was not saved'
    )
    await page.reload()
    await code.filter({ hasText: text }).waitFor()
    await waitForTools()
  }

  await reloadSaved(message)
  assert.equal(await code.textContent(), source)
  assert.deepEqual(await readRoots(), after)

  const original = await call(readWorkspace, {})
  const blocksById = new Map(original.blocks.map((block) => [block.id, block]))
  const event = original.blocks.find((block) => block.type === 'stackchan_on_button' && block.fields.BUTTON === 'c')
  assert.ok(original.rootIds.includes(event.id))
  const face = blocksById.get(event.inputs.DO)
  const balloon = blocksById.get(face.next)
  const caption = blocksById.get(balloon.inputs.TEXT)
  assert.equal(caption.fields.TEXT, message)

  const newMessage = 'WebMCP button B at dusk'
  const operations = [
    { op: 'disconnect', id: balloon.id },
    { op: 'disconnect', id: face.id },
    { op: 'connect', id: balloon.id, parentId: event.id, input: 'DO' },
    { op: 'connect', id: face.id, parentId: balloon.id },
    { op: 'set_field', id: event.id, field: 'BUTTON', value: 'b' },
    { op: 'set_field', id: face.id, field: 'EMOTION', value: 'SLEEPY' },
    { op: 'set_field', id: caption.id, field: 'TEXT', value: newMessage },
  ]
  const updated = await call(editBlocks, { expectedRevision: original.revision, operations })
  assert.notEqual(updated.revision, original.revision)
  await code.filter({ hasText: newMessage }).waitFor()
  const editedSource = await code.textContent()
  assert.ok(!editedSource.includes(message))
  assert.match(
    editedSource,
    /onButton\(robot, 'b',[\s\S]*?showBalloon\(String\(['"]WebMCP button B at dusk['"]\)\)[\s\S]*?setEmotion\(Emotion\.SLEEPY\)/
  )

  const editedRoots = await readRoots()
  assert.ok(editedRoots.find((root) => root.id === event.id).text.includes(newMessage))
  assert.deepEqual(
    editedRoots.filter((root) => root.id !== event.id),
    before
  )
  const expected = structuredClone(blocksById)
  expected.get(event.id).inputs.DO = balloon.id
  expected.get(balloon.id).next = face.id
  delete expected.get(face.id).next
  expected.get(event.id).fields.BUTTON = 'b'
  expected.get(face.id).fields.EMOTION = 'SLEEPY'
  expected.get(caption.id).fields.TEXT = newMessage

  const checkGraph = async () => {
    const graph = await call(readWorkspace, {})
    assert.deepEqual(new Map(graph.blocks.map((block) => [block.id, block])), expected)
    assert.deepEqual(new Set(graph.rootIds), new Set(original.rootIds))
    return graph.revision
  }
  assert.equal(await checkGraph(), updated.revision)
  await assert.rejects(
    call(editBlocks, {
      expectedRevision: updated.revision,
      operations: [
        { op: 'set_field', id: caption.id, field: 'TEXT', value: 'uncommitted edit' },
        { op: 'connect', id: event.id, parentId: balloon.id, input: 'TEXT' },
      ],
    })
  )
  assert.equal(await checkGraph(), updated.revision)
  assert.deepEqual(await readRoots(), editedRoots)
  assert.equal(await code.textContent(), editedSource)
  await reloadSaved(newMessage)
  await checkGraph()
  assert.deepEqual(await readRoots(), editedRoots)
  assert.equal(await code.textContent(), editedSource)
  console.log(
    `Chrome ${browser.version()}: appended a button C stack, then rewired it into a button B stack. Verified stable IDs, generated JavaScript, atomic rejection, and persistence.`
  )

  const sceneType = 'stackchan_play_named_scene'
  const scene = (id, name, durationMs, expression) => ({
    id,
    name,
    draft: { durationMs, cues: [{ atMs: 0, expression }] },
  })
  const firstScene = scene('reading', 'Read a book', 1100, 'HAPPY')
  const secondScene = scene('thinking', 'Think', 1300, 'SAD')
  const otherScene = scene('other', 'Other project scene', 1200, 'SLEEPY')
  const project = createVisualProject({
    name: 'WebMCP named scenes',
    workspace: {},
    scenes: [firstScene, secondScene],
  })
  const projectName = page.locator('#project-name')
  const awaitProject = (name) =>
    waitUntil(async () => (await projectName.inputValue()) === name, 'Project did not load')
  async function importProject(project) {
    await page.getByLabel('プロジェクトを読み込む', { exact: true }).setInputFiles({
      name: 'webmcp-scenes.stackchan-blocks.json',
      mimeType: 'application/json',
      buffer: Buffer.from(JSON.stringify(project)),
    })
    await awaitProject(project.name)
  }

  await importProject(project)
  const withScenes = await call(readWorkspace, {})
  assert.deepEqual(
    withScenes.scenes,
    project.scenes.map(({ id, name }) => ({ id, name }))
  )
  const sceneBlock = await call(describe, { type: sceneType })
  assert.deepEqual(sceneBlock.fields.find(({ name }) => name === 'SCENE_ID').options, [firstScene.id, secondScene.id])
  const sceneStack = (expectedRevision, SCENE_ID) => ({
    expectedRevision,
    blocks: [
      { id: 'startup', type: 'stackchan_on_start', inputs: { DO: 'play' } },
      { id: 'play', type: sceneType, fields: { SCENE_ID } },
    ],
  })
  await assert.rejects(call(append, sceneStack(withScenes.revision, otherScene.id)))
  assert.deepEqual(await call(readWorkspace, {}), withScenes)
  const sceneAppend = await call(append, sceneStack(withScenes.revision, firstScene.id))
  await code.filter({ hasText: /durationMs:\s*1100/ }).waitFor()
  await page.locator('.blocklyBlockCanvas').getByText(firstScene.name, { exact: true }).waitFor()
  const playId = sceneAppend.blockIds.play
  const editScene = (expectedRevision, value) =>
    call(editBlocks, {
      expectedRevision,
      operations: [{ op: 'set_field', id: playId, field: 'SCENE_ID', value }],
    })
  await assert.rejects(editScene(sceneAppend.revision, otherScene.id))
  const sceneEdit = await editScene(sceneAppend.revision, secondScene.id)
  await code.filter({ hasText: /durationMs:\s*1300/ }).waitFor()
  await page.locator('.blocklyBlockCanvas').getByText(secondScene.name, { exact: true }).waitFor()
  assert.doesNotMatch(await code.textContent(), /durationMs:\s*1100/)
  const editedSceneWorkspace = await call(readWorkspace, {})
  assert.equal(editedSceneWorkspace.revision, sceneEdit.revision)
  assert.equal(editedSceneWorkspace.blocks.find(({ id }) => id === playId).fields.SCENE_ID, secondScene.id)
  assert.equal(editedSceneWorkspace.blocks.find(({ id }) => id === sceneAppend.blockIds.startup).inputs.DO, playId)

  const otherProject = createVisualProject({
    name: 'WebMCP other project',
    workspace: {
      blocks: {
        languageVersion: 0,
        blocks: [
          {
            type: 'stackchan_on_start',
            id: sceneAppend.blockIds.startup,
            inputs: { DO: { block: { type: sceneType, id: playId, fields: { SCENE_ID: otherScene.id } } } },
          },
        ],
      },
    },
    scenes: [otherScene],
  })
  async function switchProject(name) {
    await page.getByRole('button', { name: 'プロジェクト操作', exact: true }).click()
    await page.getByRole('menuitem', { name: '最近開いたプロジェクト', exact: true }).hover()
    await page.getByText(name, { exact: true }).click()
    await awaitProject(name)
  }
  await importProject(otherProject)
  await switchProject(project.name)
  await assert.rejects(editScene(sceneEdit.revision, firstScene.id))
  const restoredWorkspace = await call(readWorkspace, {})
  assert.notEqual(restoredWorkspace.revision, sceneEdit.revision)
  assert.deepEqual(restoredWorkspace.blocks, editedSceneWorkspace.blocks)
  assert.deepEqual(restoredWorkspace.scenes, editedSceneWorkspace.scenes)

  // Create undo history in the current project, then switch to a project that shares these block IDs.
  await editScene(restoredWorkspace.revision, firstScene.id)
  await code.filter({ hasText: /durationMs:\s*1100/ }).waitFor()
  await switchProject(otherProject.name)
  const otherGraph = await call(readWorkspace, {})
  assert.equal(otherGraph.blocks.find(({ id }) => id === playId).fields.SCENE_ID, otherScene.id)
  await page.locator('.blocklyMainBackground').click()
  await page.keyboard.press('ControlOrMeta+z')
  assert.deepEqual(
    await call(readWorkspace, {}),
    otherGraph,
    'Undo in this project leaves the matching block IDs intact'
  )

  console.log(
    'Native WebMCP: discovered scene choices, appended and edited a connected scene, and isolated revisions and Undo across project switches.'
  )
} finally {
  await browser?.close()
  await server.close()
}
