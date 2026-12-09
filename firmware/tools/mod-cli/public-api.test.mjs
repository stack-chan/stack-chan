import assert from 'node:assert/strict'
import { mkdirSync, mkdtempSync, readdirSync, readFileSync, rmSync, writeFileSync } from 'node:fs'
import { tmpdir } from 'node:os'
import path from 'node:path'
import { test } from 'node:test'
import { checkImports, checkProject } from './public-api.mjs'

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
  for (const method of ['camera.open', 'audio.media.open', 'connectivity.localPeer.open', 'connectivity.audioCall.listen',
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

test('capture accepts async or sync using, explicit release, and Result transfers', () => {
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
    'if (!captured.ok) log(captured.error); return captured',
    '{ const captured = { value: 1 }; log(captured.value) } using frame = captured.value',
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

test('camera frame cleanup covers both early returns and fallthrough', () => {
  assert.deepEqual(check(camera('const frame = captured.value; if (skip) { frame.close(); return } frame.close()')), [])
  assert.deepEqual(
    check(camera('const frame = captured.value; if (skip) { using owned = frame; return } frame.close()')),
    [],
  )
})

test('conditional disposal leaves the other camera frame path open', () => {
  assert.match(
    check(camera('const frame = captured.value; if (skip) { using owned = frame } render(frame)'))[0],
    releaseDiagnostic,
  )
  assert.match(
    check(camera('const frame = captured.value; if (skip) { frame.close() } render(frame)'))[0],
    releaseDiagnostic,
  )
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

test('camera capture owns the frame before the first value access', () => {
  for (const body of [
    'if (!captured.ok) return; if (skip) return; using frame = captured.value',
    'if (!captured.ok) return',
    'if (!captured.ok || skip) return; using frame = captured.value',
  ]) {
    assert.match(check(camera(body))[0], releaseDiagnostic)
  }
  const assigned = (body) => camera(body).replace('const captured = await', 'let captured; captured = await')
  assert.match(check(assigned('if (!captured.ok) return; if (skip) return; using frame = captured.value'))[0], releaseDiagnostic)
  assert.deepEqual(check(assigned('if (!captured.ok || !captured.value) return; using frame = captured.value')), [])
})

test('camera cleanup can skip paths with an unsuccessful or empty capture', () => {
  for (const body of [
    'if (!captured.ok || !captured.value) return; using frame = captured.value',
    'if (!captured.ok) throw new Error(); if (!captured.value) return; using frame = captured.value',
    'if (captured.ok && captured.value) { using frame = captured.value }',
  ]) {
    assert.deepEqual(check(camera(body)), [])
  }
})

test('camera capture guards recognize boolean and empty-value comparisons', () => {
  for (const guard of [
    'captured.ok === false',
    'false === captured.ok',
    'captured.ok !== true',
    'true !== captured.ok',
    'captured.ok == false',
    'true != captured.ok',
    'captured.value === undefined',
    'null == captured.value',
    'captured.value == null',
  ]) {
    assert.deepEqual(check(camera(`if (${guard}) return; using frame = captured.value`)), [], guard)
  }
  for (const guard of ['captured.ok === true', 'captured.value !== undefined', 'captured.ok === undefined']) {
    assert.match(check(camera(`if (${guard}) return; using frame = captured.value`))[0], releaseDiagnostic, guard)
  }
})

test('loop-local camera capture guards allow iteration exits only without a live frame', () => {
  const loop = (body) => camera(body).replace(
    /const captured = await session.capture\(\)[\s\S]*/,
    (capture) => `for (;;) { ${capture} }`,
  )
  for (const exit of ['continue', 'break']) {
    assert.deepEqual(check(loop(`if (!captured.ok) ${exit}; using frame = captured.value`)), [])
    assert.match(check(loop(`if (captured.ok) ${exit}; using frame = captured.value`))[0], releaseDiagnostic)
    assert.deepEqual(check(loop(`try { ${exit} } finally { captured.value?.close() }`)), [])
  }
  assert.deepEqual(check(loop('while (skip) { break } using frame = captured.value')), [])
})

test('overwriting a capture binding cannot hide a live camera frame', () => {
  const mutable = (body) => camera(body).replace('const captured = await', 'let captured = await')
  assert.match(check(mutable(
    'captured = { ok: true, value: undefined }; if (!captured.value) return; using frame = captured.value',
  ))[0], releaseDiagnostic)
  assert.match(check(camera(
    'let { value: frame } = captured; frame ??= replacement; frame.close()',
  ))[0], releaseDiagnostic)
  assert.deepEqual(check(mutable('captured.value?.close(); captured = replacement')), [])
  assert.deepEqual(check(mutable('{ let captured; captured = replacement } using frame = captured.value')), [])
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

test('validates manifest sources and their relative imports outside the project', (t) => {
  const root = mkdtempSync(path.join(tmpdir(), 'stackchan-mod-sources-'))
  t.after(() => rmSync(root, { recursive: true, force: true }))
  mkdirSync(path.join(root, 'app'))
  mkdirSync(path.join(root, 'shared'))
  const manifest = path.join(root, 'app/manifest.json')
  const mod = path.join(root, 'shared/mod.ts')
  const helper = path.join(root, 'shared/helper.ts')
  writeFileSync(manifest, JSON.stringify({ modules: { mod: ['../shared/mod'] } }))
  writeFileSync(path.join(root, 'app/unused.test.ts'), "import 'stackchan/voice'")
  writeFileSync(mod, "import 'http-server-service'")
  assert.throws(() => checkProject(manifest), /mod\.ts:1:.*http-server-service/)

  writeFileSync(mod, "export * from './helper.js'")
  writeFileSync(helper, "import 'stackchan/voice'")
  assert.throws(() => checkProject(manifest), /helper\.ts:1:.*stackchan\/voice/)

  writeFileSync(helper, "import type { LiveOptions } from 'stackchan/voice'")
  assert.doesNotThrow(() => checkProject(manifest))
})

test('validates modules and includes declared by a platform', (t) => {
  const root = mkdtempSync(path.join(tmpdir(), 'stackchan-mod-platform-'))
  t.after(() => rmSync(root, { recursive: true, force: true }))
  const manifest = path.join(root, 'manifest.json')
  const platformSource = path.join(root, 'platform.ts')
  const includedSource = path.join(root, 'included.ts')
  const target = 'esp32/m5stack_cores3'
  writeFileSync(
    manifest,
    JSON.stringify({
      platforms: {
        [target]: { include: './platform.json', modules: { platform: './platform' } },
      },
    }),
  )
  writeFileSync(path.join(root, 'platform.json'), JSON.stringify({ modules: { included: './included' } }))
  writeFileSync(platformSource, "import 'http-server-service'")
  writeFileSync(includedSource, 'export {}')
  assert.throws(() => checkProject(manifest), /platform\.ts:1:.*http-server-service/)
  assert.throws(() => checkProject(manifest, target), /platform\.ts:1:.*http-server-service/)

  writeFileSync(platformSource, 'export {}')
  writeFileSync(includedSource, "import 'stackchan/voice'")
  assert.throws(() => checkProject(manifest), /included\.ts:1:.*stackchan\/voice/)
  assert.throws(() => checkProject(manifest, target), /included\.ts:1:.*stackchan\/voice/)
})

test('skips exclusion entries and filters excluded paths and patterns from module expansions', (t) => {
  const root = mkdtempSync(path.join(tmpdir(), 'stackchan-mod-exclusions-'))
  t.after(() => rmSync(root, { recursive: true, force: true }))
  const manifest = path.join(root, 'manifest.json')
  mkdirSync(path.join(root, 'src'))
  writeFileSync(
    manifest,
    JSON.stringify({
      modules: { '~': ['./standalone', './src/one.ts', { source: './src/skip-*' }], '*': './src/*' },
    }),
  )
  for (const file of ['standalone.ts', 'src/one.ts', 'src/skip-two.ts']) {
    writeFileSync(path.join(root, file), "import 'stackchan/voice'")
  }
  const included = path.join(root, 'src/included.ts')
  writeFileSync(included, 'export {}')
  assert.doesNotThrow(() => checkProject(manifest))
  writeFileSync(included, "import 'stackchan/voice'")
  assert.throws(() => checkProject(manifest), /included\.ts:1:.*stackchan\/voice/)
})

test('applies the selected platform exclusions to modules inherited from included manifests', (t) => {
  const root = mkdtempSync(path.join(tmpdir(), 'stackchan-mod-target-exclusions-'))
  t.after(() => rmSync(root, { recursive: true, force: true }))
  const manifest = path.join(root, 'manifest.json')
  writeFileSync(
    manifest,
    JSON.stringify({
      include: './shared.json',
      platforms: { 'esp32/*': { modules: { '~': './internal' } } },
    }),
  )
  writeFileSync(path.join(root, 'shared.json'), JSON.stringify({ modules: { '*': './*' } }))
  writeFileSync(path.join(root, 'internal.ts'), "import 'stackchan/voice'")
  assert.doesNotThrow(() => checkProject(manifest, 'esp32/m5stack_cores3'))
  assert.throws(() => checkProject(manifest, 'lin/m5stack'), /internal\.ts:1:.*stackchan\/voice/)
})

test('expands build variables in includes, modules, and platform exclusions', (t) => {
  const root = mkdtempSync(path.join(tmpdir(), 'stackchan-mod-build-variables-'))
  t.after(() => rmSync(root, { recursive: true, force: true }))
  const manifest = path.join(root, 'manifest.json')
  mkdirSync(path.join(root, 'shared/src'), { recursive: true })
  writeFileSync(
    manifest,
    JSON.stringify({
      build: { SHARED: './shared', CONFIG: '$(SHARED)/config.json' },
      include: ['$(CONFIG)', '$(MORE)'],
      modules: { mod: { source: '$(SRC)/mod' }, missing: '$(UNKNOWN)/mod' },
      platforms: {
        'esp32/*': { build: { CONFIG: '$(SHARED)/platform.json' }, modules: { '~': '$(SRC)/skip' } },
      },
    }),
  )
  writeFileSync(path.join(root, 'shared/config.json'), JSON.stringify({ build: { SRC: './src' } }))
  writeFileSync(
    path.join(root, 'shared/platform.json'),
    JSON.stringify({ build: { SRC: './src', MORE: './more.json' } }),
  )
  writeFileSync(path.join(root, 'shared/more.json'), JSON.stringify({ modules: { extra: '$(SRC)/skip', included: '$(SRC)/included' } }))
  const mod = path.join(root, 'shared/src/mod.ts')
  writeFileSync(mod, "import 'http-server-service'")
  writeFileSync(path.join(root, 'shared/src/skip.ts'), "import 'stackchan/voice'")
  assert.throws(() => checkProject(manifest), /mod\.ts:1:.*http-server-service/)
  assert.throws(() => checkProject(manifest, 'esp32/m5stack_cores3'), /mod\.ts:1:.*http-server-service/)
  writeFileSync(mod, 'export {}')
  const included = path.join(root, 'shared/src/included.ts')
  writeFileSync(included, "import 'stackchan/voice'")
  assert.throws(() => checkProject(manifest, 'esp32/m5stack_cores3'), /included\.ts:1:.*stackchan\/voice/)
  writeFileSync(included, 'export {}')
  assert.doesNotThrow(() => checkProject(manifest, 'esp32/m5stack_cores3'))
})

test('resolves the archive name from build and platform overrides', (t) => {
  const root = mkdtempSync(path.join(tmpdir(), 'stackchan-mod-name-'))
  t.after(() => rmSync(root, { recursive: true, force: true }))
  const manifest = path.join(root, 'manifest.json')
  writeFileSync(manifest, '{}')
  assert.equal(checkProject(manifest, 'esp32/m5stack_cores3').archiveName, path.basename(root))

  writeFileSync(
    manifest,
    JSON.stringify({
      build: { NAME: '$(MOD_TITLE)' },
      platforms: { 'esp32/*': { build: { NAME: '$(MOD_TITLE)-esp32' } } },
    }),
  )
  const env = { MOD_TITLE: 'custom' }
  assert.equal(checkProject(manifest, 'lin/m5stack', env).archiveName, 'custom')
  assert.equal(checkProject(manifest, 'esp32/m5stack_cores3', env).archiveName, 'custom-esp32')
})

test('expands compiler platform variables in the archive name', (t) => {
  const root = mkdtempSync(path.join(tmpdir(), 'stackchan-mod-platform-name-'))
  t.after(() => rmSync(root, { recursive: true, force: true }))
  const manifest = path.join(root, 'manifest.json')
  writeFileSync(
    manifest,
    JSON.stringify({
      build: { NAME: 'demo-$(PLATFORM)' },
      platforms: { 'esp32/*': { build: { NAME: 'demo-$(PLATFORM)-$(SUBPLATFORM)' } } },
    }),
  )

  assert.equal(checkProject(manifest, 'esp32', {}).archiveName, 'demo-esp32')
  assert.equal(checkProject(manifest, 'esp32/m5stack_cores3', {}).archiveName, 'demo-esp32-m5stack_cores3')
})

test('uses conditional build defaults only for undefined variables', (t) => {
  const root = mkdtempSync(path.join(tmpdir(), 'stackchan-mod-build-defaults-'))
  t.after(() => rmSync(root, { recursive: true, force: true }))
  const manifest = path.join(root, 'manifest.json')
  mkdirSync(path.join(root, 'src'))
  writeFileSync(path.join(root, 'src/mod.ts'), "import 'stackchan/voice'")
  writeFileSync(manifest, JSON.stringify({ build: { 'SRC ?=': './src' }, modules: { mod: '$(SRC)/mod' } }))
  assert.throws(() => checkProject(manifest, 'esp32', {}), /mod\.ts:1:.*stackchan\/voice/)
  assert.doesNotThrow(() => checkProject(manifest, 'esp32', { SRC: './alternate' }))
  writeFileSync(manifest, JSON.stringify({ build: { 'LABEL?=': 'custom', NAME: '$(LABEL?=)' } }))
  assert.equal(checkProject(manifest, 'esp32', {}).archiveName, 'custom')
})

test('a reassigned capture flag cannot prove the frame is absent', () => {
  assert.match(check(camera(
    'let ok = captured.ok; ok = false; if (ok === false) return; captured.value?.close()',
  ))[0], releaseDiagnostic)
})

test('destructuring assignments can overwrite a capture binding', () => {
  for (const overwrite of [
    '[captured] = [empty]',
    '({ result: [captured = empty] } = replacement)',
    '({ captured } = replacement)',
  ]) {
    const source = camera(`; ${overwrite}; captured.value?.close()`).replace('const captured =', 'let captured =')
    assert.match(check(source)[0], releaseDiagnostic, overwrite)
  }
})

test('reassigning a frame alias preserves release through the original capture', () => {
  assert.deepEqual(check(camera('let frame = captured.value; frame = undefined; captured.value?.close()')), [])
  assert.match(check(camera('let frame = captured.value; frame = undefined; frame?.close()'))[0], releaseDiagnostic)
})

test('a capture assigned in a loop can be released after breaking', () => {
  const loop = (exit) => camera('').replace(
    'const captured = await session.capture()',
    `let captured; for (;;) { captured = await session.capture(); if (captured.ok) ${exit} }
    captured.value?.close()`,
  )
  assert.deepEqual(check(loop('break')), [])
  for (const exit of ['continue', 'return', 'throw new Error()']) {
    assert.match(check(loop(exit))[0], releaseDiagnostic, exit)
  }
})

test('a labeled loop can release its successful capture after breaking', () => {
  const source = camera('captured.value?.close()').replace(
    'const captured = await session.capture()',
    'let captured; outer: for (;;) { captured = await session.capture(); if (captured.ok) break outer }',
  )
  assert.deepEqual(check(source), [])
  assert.match(check(source.replace('captured.value?.close()', ''))[0], releaseDiagnostic)
})

test('for-of and for-in targets invalidate capture guards', () => {
  for (const loop of ['for (ok of [false]) {}', 'for (ok in { "": true }) {}']) {
    assert.match(check(camera(`let ok = captured.ok; ${loop} if (!ok) return; captured.value?.close()`))[0], releaseDiagnostic)
  }
})

test('a frame can be assigned to a predeclared binding before release', () => {
  assert.deepEqual(check(camera('let frame; frame = captured.value; frame?.close()')), [])
  assert.deepEqual(check(camera('let frame; if (flag) { frame = captured.value; frame?.close() } else captured.value?.close()')), [])
  assert.match(check(camera('let frame; if (flag) frame = captured.value; frame?.close()'))[0], releaseDiagnostic)
})

test('branch and nested function writes do not establish a capture alias', () => {
  for (const write of ['if (flag) alias = captured', 'function assign() { alias = captured }']) {
    assert.match(check(camera(`let alias = {}; ${write}; alias.value?.close()`))[0], releaseDiagnostic)
  }
  assert.deepEqual(check(camera('let alias = captured; function clear() { alias = {} } alias.value?.close()')), [])
  assert.match(
    check(camera('let alias = captured; function clear() { alias = {} } clear(); alias.value?.close()'))[0],
    releaseDiagnostic,
  )
})

test('calls to local function values can clear a camera frame alias', () => {
  for (const clear of ['() => { frame = undefined }', 'function () { frame = undefined }']) {
    const body = `let frame = captured.value; const clear = ${clear};`
    assert.deepEqual(check(camera(`${body} frame?.close()`)), [])
    assert.match(check(camera(`${body} clear(); frame?.close()`))[0], releaseDiagnostic)
  }
})

test('an early exit from a block can bypass a camera frame assignment', () => {
  for (const exit of ['break done', 'return', 'throw new Error()']) {
    assert.match(
      check(camera(`let frame; done: { if (flag) ${exit}; frame = captured.value } frame?.close()`))[0],
      releaseDiagnostic,
      exit,
    )
  }
  assert.deepEqual(check(camera('let frame; done: { frame = captured.value } frame?.close()')), [])
})

test('both branches must assign the same camera frame origin before a shared close', () => {
  const body = (otherwise) =>
    camera(`let frame; if (flag) { frame = captured.value } else { ${otherwise} } frame?.close()`)
  assert.deepEqual(check(body('frame = captured.value')), [])
  for (const otherwise of ['', 'frame = replacement', 'frame = captured']) {
    assert.match(check(body(otherwise))[0], releaseDiagnostic, otherwise)
  }
})
