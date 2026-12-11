import assert from 'node:assert/strict'
import { existsSync } from 'node:fs'
import { basename, join } from 'node:path'
import { setTimeout as delay } from 'node:timers/promises'
import { fileURLToPath } from 'node:url'
import { chromium } from 'playwright-core'
import { createServer } from 'vite'
import { resolveChromium } from '../test-preview-server.mjs'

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
  const roots = page.locator('.blocklySvg > .blocklyWorkspace > .blocklyBlockCanvas > g[data-id]')
  const readRoots = () =>
    roots.evaluateAll((nodes) =>
      nodes
        .map((node) => ({ id: node.getAttribute('data-id'), text: node.textContent.replaceAll('\u00a0', ' ') }))
        .sort((a, b) => a.id.localeCompare(b.id))
    )
  const code = page.locator('[role="tabpanel"] pre code')
  const message = 'WebMCP button C at noon'
  await waitUntil(
    () =>
      page.evaluate(
        async (names) => {
          const tools = await document.modelContext?.getTools()
          return names.every((name) => tools?.some((tool) => tool.name === name))
        },
        [describe, append]
      ),
    'Native Blockly tools did not register'
  )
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

  await waitUntil(
    () =>
      page.evaluate(async (text) => {
        const { createProjectStorage } = await import('/editor/project-storage.mjs')
        const state = await createProjectStorage().loadState()
        return JSON.stringify(state?.currentProject?.workspace ?? {}).includes(text)
      }, message),
    'Blockly edit was not saved'
  )
  await page.reload()
  await code.filter({ hasText: message }).waitFor()
  assert.equal(await code.textContent(), source)
  assert.deepEqual(await readRoots(), after)
  console.log(
    `Chrome ${browser.version()}: added a button C handler, emotion, balloon, and text; checked generated JavaScript, stale replay, invalid connection, and reload.`
  )
} finally {
  await browser?.close()
  await server.close()
}
