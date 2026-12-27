import assert from 'node:assert/strict'
import { execFileSync } from 'node:child_process'
import { mkdirSync, mkdtempSync, rmSync, writeFileSync } from 'node:fs'
import { tmpdir } from 'node:os'
import { join } from 'node:path'
import { test } from 'node:test'
import { isHardwarePackageAddition, parsePushUpdates, planChecks, pushPaths, verifiedPrScope } from '../preflight.mjs'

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
  const plan = planChecks(['firmware/ports/moddable/mods/examples/pose_sync/mod.ts'], { hasManifest: () => true })
  assert.ok(plan.some(({ name }) => name === 'xs'))
  assert.ok(plan.some(({ name }) => name === 'gallery'))
  assert.ok(!plan.some(({ name }) => name === 'release'))
  assert.deepEqual(plan.find(({ name }) => name === 'mod')?.commands, [
    ['npm', 'run', 'mod:build', '--', 'mods/examples/pose_sync/manifest.json'],
  ])
})

test('shared API, unknown paths and removed MODs select full checks', () => {
  for (const path of [
    'firmware/ports/moddable/host/app/runtime-context.ts',
    'unknown/path',
    'firmware/ports/moddable/mods/examples/deleted/mod.ts',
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
    planChecks(['firmware/ports/moddable/mods/examples/pose_sync/mod.ts'], { hasManifest: () => true }),
  ]
  for (const plan of plans) {
    const commands = plan.flatMap(({ commands }) => commands.map((command) => command.join(' ')))
    const ordered = [
      'npm run build:editor-tools',
      'npm run build:wasm',
      'npm --prefix ../../../web run build',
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

const hardwarePaths = [
  'firmware/ports/moddable/scripts/hardware-test.mjs',
  'firmware/ports/moddable/scripts/hardware-test.test.mjs',
  'firmware/ports/moddable/docs/host/hardware-test.md',
  'firmware/ports/moddable/docs/README.md',
  'firmware/ports/moddable/package.json',
]
const hardwareOptions = { hasHardwareTest: true, hardwarePackageOnly: true }
const originalPackage = {
  name: 'firmware',
  scripts: { 'test:unit': 'node --test test.mjs other.mjs', 'test:build': 'build' },
  dependencies: { some: '1.0.0' },
}
const hardwarePackage = {
  ...originalPackage,
  scripts: {
    ...originalPackage.scripts,
    'test:unit': 'node --test test.mjs scripts/hardware-test.test.mjs other.mjs',
    'test:hardware': 'node scripts/hardware-test.mjs',
  },
}
const encode = (value) => JSON.stringify(value)

test('standalone hardware test CLI addition runs fast and targeted regression checks without SDK', () => {
  assert.deepEqual(names(hardwarePaths, hardwareOptions), ['biome', 'fast', 'hardwareTest'])
  assert.deepEqual(planChecks(hardwarePaths, hardwareOptions).find(({ name }) => name === 'hardwareTest').commands, [
    ['node', '--test', 'scripts/hardware-test.test.mjs', '../../../web/editor/esptool-installer.test.mjs'],
    ['npm', 'run', 'test:hardware', '--', '--help'],
  ])
  for (const options of [{}, { hasHardwareTest: true }]) assert.ok(names(hardwarePaths, options).includes('release'))
  for (const path of [
    'firmware/ports/moddable/host/app/runtime-context.ts',
    'firmware/ports/moddable/package-lock.json',
    'unknown/path',
  ]) {
    assert.ok(names([...hardwarePaths, path], hardwareOptions).includes('release'))
  }
  assert.ok(names(hardwarePaths, { ...hardwareOptions, full: true }).includes('release'))
  assert.ok(names([], { ...hardwareOptions, full: true }).includes('hardwareTest'))
  assert.ok(names(['firmware/ports/moddable/host/runtime-context.ts'], hardwareOptions).includes('hardwareTest'))
  assert.ok(!names([], { full: true }).includes('hardwareTest'))
})

test('package exception allows only the exact standalone hardware script and unit-test registration', () => {
  assert.equal(isHardwarePackageAddition(encode(originalPackage), encode(hardwarePackage)), true)
  const variants = [
    { ...hardwarePackage, dependencies: { some: '2.0.0' } },
    { ...hardwarePackage, scripts: { ...hardwarePackage.scripts, 'test:build': 'changed' } },
    { ...hardwarePackage, scripts: { ...hardwarePackage.scripts, 'test:hardware': 'other' } },
    { ...hardwarePackage, scripts: { ...hardwarePackage.scripts, 'test:unit': originalPackage.scripts['test:unit'] } },
    {
      ...hardwarePackage,
      scripts: { ...hardwarePackage.scripts, 'test:unit': 'node --test scripts/hardware-test.test.mjs other.mjs' },
    },
  ]
  for (const changed of variants)
    assert.equal(isHardwarePackageAddition(encode(originalPackage), encode(changed)), false)
  assert.equal(isHardwarePackageAddition('bad json', encode(hardwarePackage)), false)
})

test('verified PR target excludes target-parent changes but retains old PR changes including reverts', (t) => {
  const dir = mkdtempSync(join(tmpdir(), 'preflight-verified-scope-'))
  t.after(() => rmSync(dir, { recursive: true, force: true }))
  const run = (...args) =>
    execFileSync('git', args, { cwd: dir, encoding: 'utf8', stdio: ['ignore', 'pipe', 'ignore'] })
  const set = (file, body) => {
    mkdirSync(join(dir, file, '..'), { recursive: true })
    writeFileSync(join(dir, file), body)
  }
  const commit = (message) => {
    run('add', '.')
    run('commit', '-qm', message)
    return run('rev-parse', 'HEAD').trim()
  }
  run('init', '-q', '-b', 'develop')
  run('config', 'user.name', 'Preflight Test')
  run('config', 'user.email', 'preflight@example.invalid')
  run('config', 'commit.gpgsign', 'false')
  // Isolate fixture commits from local hooks.
  run('config', 'core.hooksPath', join(dir, 'no-hooks'))
  set('firmware/ports/moddable/package.json', encode(originalPackage))
  set('firmware/ports/moddable/host/target-only.ts', 'base')
  set('firmware/ports/moddable/host/reverted.ts', 'base')
  const base = commit('base')
  run('checkout', '-qb', 'topic')
  set('firmware/ports/moddable/package.json', encode(hardwarePackage))
  set('firmware/ports/moddable/scripts/hardware-test.mjs', 'export {}')
  set('firmware/ports/moddable/scripts/hardware-test.test.mjs', 'export {}')
  set('firmware/ports/moddable/host/reverted.ts', 'old PR change')
  const oldHead = commit('old PR')
  run('checkout', '-q', 'develop')
  set('firmware/ports/moddable/host/target-only.ts', 'merged develop')
  const target = commit('target advanced')
  run('checkout', '-q', 'topic')
  run('merge', '--no-edit', 'develop')
  set('firmware/ports/moddable/host/reverted.ts', 'base')
  const head = commit('revert old PR path')
  const update = { local: head, remote: oldHead, remoteRef: 'refs/heads/topic' }
  const url = 'https://github.com/stack-chan/stack-chan.git'
  const candidate = {
    state: 'open',
    head: { sha: oldHead, ref: 'topic', repo: { full_name: 'stack-chan/stack-chan' } },
    base: { sha: target, ref: 'develop', repo: { full_name: 'stack-chan/stack-chan' } },
  }
  const remoteRun = (...args) => {
    if (args[0] === 'ls-remote') {
      assert.deepEqual(args, ['ls-remote', '--exit-code', url, 'refs/heads/develop'])
      return `${target}\trefs/heads/develop\n`
    }
    return run(...args)
  }
  const successfulRun = (repo, workflow, branch, sha) => {
    assert.equal(repo, 'stack-chan/stack-chan')
    assert.ok(['build.yml', 'bundle.yml'].includes(workflow))
    const names =
      workflow === 'build.yml'
        ? [
            'changes',
            'test-fast',
            'biome',
            'test-moddable (0)',
            'test-moddable (1)',
            'test-smoke',
            'web-visual',
            'test',
          ]
        : [
            'Bundle web artifacts',
            'Release build (m5stack)',
            'Release build (m5stack_core2)',
            'Release build (m5stack_cores3)',
            'Release build (m5stackchan_cores3)',
            'Release build (m5stack_stopwatch)',
            'Release build (stackchan_rt)',
            'Release build (takao_core2_sg90)',
            'build',
          ]
    return {
      repository: { full_name: repo },
      head_branch: branch,
      head_sha: sha,
      event: 'push',
      status: 'completed',
      conclusion: 'success',
      jobs: names.map((name) => ({ name, head_sha: sha, status: 'completed', conclusion: 'success' })),
    }
  }
  const verify = (update, url, run, getPrs, getRun = successfulRun) => verifiedPrScope(update, url, run, getPrs, getRun)
  const resolve = (ref) =>
    verify(ref, url, remoteRun, (repo, branch) => {
      assert.equal(repo, 'stack-chan/stack-chan')
      assert.equal(branch, 'topic')
      return [candidate]
    })
  assert.deepEqual(
    verify(update, url, remoteRun, () => [
      {
        ...candidate,
        base: { ...candidate.base, sha: base },
      },
    ]),
    [
      [base, oldHead],
      [target, head],
    ],
  )
  assert.deepEqual(resolve(update), [
    [base, oldHead],
    [target, head],
  ])
  const scoped = pushPaths([update], remoteRun, { resolvePrScope: resolve })
  assert.ok(!scoped.paths.includes('firmware/ports/moddable/host/target-only.ts'))
  assert.ok(scoped.paths.includes('firmware/ports/moddable/host/reverted.ts'))
  assert.equal(scoped.hardwarePackageOnly, true)
  assert.ok(names(scoped.paths, { ...hardwareOptions, ...scoped }).includes('release'))
  const original = pushPaths([update], remoteRun)
  assert.ok(original.paths.includes('firmware/ports/moddable/host/target-only.ts'))

  const rejected = [
    [],
    [candidate, candidate],
    [{ ...candidate, state: 'closed' }],
    [{ ...candidate, head: { ...candidate.head, sha: target } }],
    [{ ...candidate, head: { ...candidate.head, repo: { full_name: 'other/repo' } } }],
    [{ ...candidate, base: { ...candidate.base, repo: { full_name: 'other/repo' } } }],
    [{ ...candidate, base: { ...candidate.base, sha: oldHead } }],
    [{ ...candidate, base: { ...candidate.base, ref: 'integration' } }],
  ]
  for (const prs of rejected)
    assert.equal(
      verify(update, url, remoteRun, () => prs),
      null,
    )
  assert.equal(
    verify(update, 'https://example.invalid/stack-chan/stack-chan', remoteRun, () => [candidate]),
    null,
  )
  assert.equal(
    verify(
      update,
      url,
      (...args) => (args[0] === 'ls-remote' ? `${base}\trefs/heads/develop` : run(...args)),
      () => [candidate],
    ),
    null,
  )
  assert.equal(
    verify({ ...update, local: target }, url, remoteRun, () => [candidate]),
    null,
  )
  assert.deepEqual(pushPaths([update], remoteRun, { resolvePrScope: () => null }), original)
  for (const invalid of [
    null,
    { conclusion: 'failure' },
    { status: 'in_progress' },
    { head_sha: base },
    { head_branch: 'main' },
    { event: 'pull_request' },
    { repository: { full_name: 'other/repo' } },
  ]) {
    assert.equal(
      verify(
        update,
        url,
        remoteRun,
        () => [candidate],
        (...args) => (invalid === null ? null : { ...successfulRun(...args), ...invalid }),
      ),
      null,
    )
  }
  assert.equal(
    verify(
      update,
      url,
      remoteRun,
      () => [candidate],
      (...args) => (args[1] === 'bundle.yml' ? null : successfulRun(...args)),
    ),
    null,
  )
  assert.equal(
    verify(
      update,
      url,
      remoteRun,
      () => [candidate],
      () => {
        throw new Error('network unavailable')
      },
    ),
    null,
  )
  for (const mutate of [
    (jobs) => jobs.slice(1),
    (jobs) => jobs.map((job) => ({ ...job, conclusion: 'skipped' })),
    (jobs) => jobs.map((job) => ({ ...job, head_sha: base })),
    (jobs) => [...jobs, jobs[0]],
  ]) {
    assert.equal(
      verify(
        update,
        url,
        remoteRun,
        () => [candidate],
        (...args) => {
          const run = successfulRun(...args)
          return { ...run, jobs: mutate(run.jobs) }
        },
      ),
      null,
    )
  }
})
