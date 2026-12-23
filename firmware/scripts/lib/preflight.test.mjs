import assert from 'node:assert/strict'
import { test } from 'node:test'
import { parsePushUpdates, planChecks, pushPaths, spawnArgs } from '../preflight.mjs'

const names = (paths, options) => planChecks(paths, options).map(({ name }) => name)
const local = 'a'.repeat(40)
const remote = 'b'.repeat(40)
const zero = '0'.repeat(40)

test('documentation skips checks but specifications do not', () => {
  assert.deepEqual(names(['README.md', 'docs/guide.md']), [])
  assert.ok(names(['docs/specs/mod-api.md']).includes('xs'))
})

test('web-only changes avoid device release builds', () => {
  assert.deepEqual(names(['web/src/app.tsx']), ['web'])
  assert.deepEqual(names(['web/editor/blocks.js']), ['wasm', 'web', 'visual'])
})

test('standalone MOD selects its build and dependent test suites', () => {
  const plan = planChecks(['firmware/mods/examples/pose_sync/mod.ts'], { hasManifest: () => true })
  assert.ok(plan.some(({ name }) => name === 'xs'))
  assert.ok(plan.some(({ name }) => name === 'gallery'))
  assert.ok(!plan.some(({ name }) => name === 'release'))
  assert.deepEqual(plan.find(({ name }) => name === 'mod')?.commands, [
    ['npm', 'run', 'mod:build', '--', 'mods/examples/pose_sync/manifest.json'],
  ])
})

test('shared API, unknown paths and removed MODs select full checks', () => {
  for (const path of [
    'firmware/host/app/runtime-context.ts',
    'unknown/path',
    'firmware/mods/examples/deleted/mod.ts',
  ]) {
    const selected = names([path])
    for (const name of ['xs', 'smoke', 'wasm', 'release']) assert.ok(selected.includes(name))
  }
  assert.ok(names([], { full: true }).includes('release'))
})

test('parses exact Git pre-push ref updates, excluding tag pushes and branch deletions', () => {
  const input = [
    `refs/heads/topic ${local} refs/heads/topic ${remote}`,
    `(delete) ${zero} refs/heads/old ${remote}`,
    `refs/tags/v1 ${local} refs/tags/v1 ${zero}`,
  ].join('\n')
  assert.deepEqual(parsePushUpdates(input), [
    { localRef: 'refs/heads/topic', local, remoteRef: 'refs/heads/topic', remote },
  ])
  assert.throws(() => parsePushUpdates('bad input'))
})

test('uses remote and local OIDs and retains deleted paths and spaces', () => {
  const result = pushPaths([{ local, remote }], (...args) => {
    assert.deepEqual(args, ['diff', '--no-renames', '--name-only', '-z', remote, local, '--'])
    return 'firmware/old.ts\0web/a b.ts\0'
  })
  assert.deepEqual(result, { paths: ['firmware/old.ts', 'web/a b.ts'], full: false })
})

test('new branches and unavailable remote objects fall back to full checks', () => {
  assert.deepEqual(pushPaths([{ local, remote: zero }]), { paths: [], full: true })
  assert.deepEqual(
    pushPaths([{ local, remote }], () => {
      throw new Error('missing object')
    }),
    { paths: [], full: true },
  )
})

test('gallery staging follows fresh editor tools, WASM and web build in full and standalone MOD plans', () => {
  const plans = [
    planChecks([], { full: true }),
    planChecks(['firmware/mods/examples/pose_sync/mod.ts'], { hasManifest: () => true }),
  ]
  for (const plan of plans) {
    const commands = plan.flatMap(({ commands }) => commands.map((command) => command.join(' ')))
    const ordered = [
      'npm run build:editor-tools',
      'npm run build:wasm',
      'npm --prefix ../web run build',
      'node scripts/build-gallery-mods.mjs',
    ]
    let previous = -1
    for (const command of ordered) {
      const index = commands.indexOf(command)
      assert.ok(index > previous, `Expected ${command} after its prerequisites`)
      previous = index
    }
  }
})

test('direct Windows npm tools use the bundled CLI and preserve argument boundaries', () => {
  const node = 'C:\\Program Files\\nodejs\\node.exe'
  const args = ['run', 'a & b', '', '--', 'x y']
  for (const tool of ['npm', 'npx']) {
    assert.deepEqual(spawnArgs([tool, ...args], 'win32', node), [
      node,
      `C:\\Program Files\\nodejs\\node_modules\\npm\\bin\\${tool}-cli.js`,
      ...args,
    ])
    assert.deepEqual(spawnArgs([tool, ...args], 'linux', '/usr/bin/node'), [tool, ...args])
  }
  assert.deepEqual(spawnArgs(['bash', '-c', 'exec "$@"'], 'win32', node), ['bash', '-c', 'exec "$@"'])
})
