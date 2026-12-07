import assert from 'node:assert/strict'
import { readdirSync, readFileSync } from 'node:fs'
import { test } from 'node:test'
import { checkImports } from './public-api.mjs'

const check = (source) => checkImports('src/mod.ts', source)

test('mini-app create detects outer context in methods, inline callbacks, and local definitions', () => {
  for (const registration of [
    'ctx.ui.miniApps.register({ create({ context }) { ctx.log.info("captured") } })',
    'ctx.ui.miniApps.register(({ context }) => ({ ctx }))',
    'const app = { create: () => ctx.ui }; ctx.ui.miniApps.register(app)',
    'const app = { create() { return ctx.ui } }; const alias = app; const next = alias; ctx.ui.miniApps.register(next)',
  ]) {
    assert.deepEqual(check(`defineMod({
      setup(ctx) {
        ${registration}
      }
    })`), [
      'src/mod.ts:3: mini-app create() must use its own ({ context }) parameter instead of capturing the outer MOD context',
    ])
  }
})

test('mini-app create accepts its own context, shadowed bindings and property names', () => {
  assert.deepEqual(check(`defineMod({
    setup(ctx) {
      ctx.ui.miniApps.register({ create({ context }) { return context.ui } })
      ctx.ui.miniApps.register({ create({ context: ctx }) { return ctx.ui } })
      ctx.ui.miniApps.register({ create() { const ctx = {}; return { ctx } } })
      ctx.ui.miniApps.register({ create({ context }) { return { ctx: context }.ctx } })
      ctx.ui.miniApps.register({ create({ context }) { return context.ui } }, () => ctx)
    }
  })`), [])
})

test('mini-app create detects aliases of the outer context and its capabilities', () => {
  for (const [binding, reference] of [
    ['const outer = ctx', 'outer.ui'],
    ['const { ui } = ctx', 'ui'],
    ['const drawer = ctx.ui.drawer', 'drawer'],
  ]) {
    assert.match(check(`defineMod({ setup(ctx) {
      ${binding}
      ctx.ui.miniApps.register({ create({ context }) { return ${reference} } })
    } })`)[0], /capturing the outer MOD context/)
  }
  assert.deepEqual(check(`defineMod({ setup(ctx) {
    const outer = ctx
    ctx.ui.miniApps.register({ create({ context: outer }) { return outer.ui } })
  } })`), [])
})

const setup = (body) => `defineMod({ async setup(ctx) { ${body} } })`

test('bare high-risk context calls report ignored Results, including bare await', () => {
  for (const method of ['camera.open', 'audio.media.open', 'connectivity.localPeer.open',
    'motion.acquireTorque', 'audio.record', 'scene.create']) {
    assert.match(check(setup(`await (ctx.${method}())`))[0], /src\/mod.ts:1: check the Result/)
  }
  assert.deepEqual(check(setup(`
    const result = await ctx.camera.open()
    if (!result.ok) return result
    return ctx.motion.acquireTorque()
  `)), [])
})

test('resource calls through aliases and destructured MOD or mini-app capabilities report ignored Results', () => {
  for (const body of [
    'const cam = ctx.camera; await cam.open()',
    'const { acquireTorque } = ctx.motion; await acquireTorque()',
    'const { open: start } = ctx.audio.media; await start()',
    'const { record } = ctx.audio; await record()',
    'const { create } = ctx.scene; create()',
    'const { motion } = ctx; await motion.acquireTorque()',
    'const { audio: { media: player } } = ctx; await player.open()',
    'ctx.ui.miniApps.register({ async create({ context: app }) { await app.motion.acquireTorque() } })',
  ]) {
    assert.deepEqual(check(setup(body)), ['src/mod.ts:1: check the Result and manage the returned handle'])
  }
})

test('unrelated helpers and shadowed aliases do not produce resource diagnostics', () => {
  assert.deepEqual(check(setup(`
    const helper = { scene: { create() {} } }
    helper.scene.create()
    const tracker = { capture() { return { value: 1 } } }
    const snapshot = tracker.capture()
    render(snapshot.value)
    const { motion } = ctx
    { const motion = { acquireTorque() {} }; motion.acquireTorque() }
  `)), [])
})

const camera = (body, receiver = 'session') => setup(`
  const { camera: cam } = ctx
  const opened = await cam.open()
  if (!opened.ok) return
  await using session = opened.value
  const captured = await ${receiver}.capture()
  ${body}
`)
const releaseDiagnostic = /release CameraFrame with using frame = \.\.\. or frame.close\(\)/

test('a camera frame must be released even when its session or an unrelated resource is released', () => {
  for (const body of [
    'const frame = captured.value; render(frame); render(captured.value)',
    'render(captured.value); session.close()',
    'const { value: frame } = captured; render(frame)',
    'render(captured.value); using other = disposable',
    'const frame = captured.value; { const frame = other; frame.close() }',
    'const first = captured.value; const second = await session.capture(); second.value.close(); render(first)',
  ]) {
    const diagnostics = check(camera(body))
    assert.equal(diagnostics.length, 1, body)
    assert.match(diagnostics[0], releaseDiagnostic)
  }
  assert.match(check(camera('render(captured.value)', 'opened.value'))[0], releaseDiagnostic)
})

test('capture accepts async or sync using, explicit release, and unused failure Results', () => {
  for (const body of [
    'using frame = captured.value; render(frame)',
    'await using frame = captured.value; render(frame)',
    'const frame = captured.value; try { render(frame) } finally { frame.close() }',
    'const frame = captured.value; frame[Symbol.dispose]()',
    'const frame = captured.value; (frame.close())',
    'const frame = captured.value; const alias = frame; alias.close()',
    'return captured.value',
    'const frame = captured.value; return frame',
    'const frame = captured.value; try { return render(frame) } finally { frame.close() }',
    'captured.value?.close?.()',
    'captured.value[Symbol.dispose]()',
    'const { value: frame } = captured; frame.close()',
    'if (!captured.ok) log(captured.error)',
    '{ const captured = { value: 1 }; log(captured.value) }',
  ]) {
    assert.deepEqual(check(camera(body)), [])
  }
})

const examples = new URL('./examples/', import.meta.url)
const exampleNames = readdirSync(examples).filter((name) => /^0[0-8]-/.test(name))
test('all nine bundled examples pass the public API checks', () => {
  assert.equal(exampleNames.length, 9)
  for (const name of exampleNames) {
    const dir = new URL(`${name}/`, examples)
    for (const file of readdirSync(dir, { recursive: true }).filter((file) => /\.(?:tsx?|jsx?|[cm][jt]s)$/.test(file))) {
      assert.deepEqual(checkImports(`${name}/${file}`, readFileSync(new URL(file, dir), 'utf8')), [])
    }
  }
})

test('an early exit can bypass explicit camera frame release', () => {
  for (const exit of ['return', 'throw new Error()']) {
    assert.match(check(camera(`const frame = captured.value; if (skip) ${exit}; frame.close()`))[0], releaseDiagnostic)
  }
  assert.match(
    check(camera('const frame = captured.value; if (skip) return; frame[Symbol.dispose]()'))[0],
    releaseDiagnostic,
  )
})

test('camera frame tracing follows destructured open and capture methods', () => {
  assert.match(
    check(
      setup(`
    const { open } = ctx.camera
    const opened = await open()
    const { capture: take } = opened.value
    const captured = await take()
    render(captured.value)
  `),
    )[0],
    releaseDiagnostic,
  )
})

test('mini-app definition alias cycles terminate without a diagnostic', () => {
  assert.deepEqual(check(setup('const first = second; const second = first; ctx.ui.miniApps.register(second)')), [])
})
