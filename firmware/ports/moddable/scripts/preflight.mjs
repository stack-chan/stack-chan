import { execFileSync, spawnSync } from 'node:child_process'
import { existsSync, readFileSync } from 'node:fs'
import { join } from 'node:path'
import { fileURLToPath, pathToFileURL } from 'node:url'
import { isDeepStrictEqual } from 'node:util'
import { scope } from './lib/check-scope.mjs'

const root = fileURLToPath(new URL('../../../../', import.meta.url))
const firmware = join(root, 'firmware/ports/moddable')
const zero = /^0+$/
const oid = /^(?:[0-9a-f]{40}|[0-9a-f]{64})$/
const releases = [
  'm5stack',
  'm5stack_core2',
  'm5stack_cores3',
  'm5stackchan_cores3',
  'stackchan_rt',
  'takao_core2_sg90',
]

const npm = (script, ...args) => ['npm', 'run', script, ...args]
const web = (script) => ['npm', '--prefix', '../../../web', 'run', script]
const checks = {
  biome: [['npx', 'biome', 'ci', '.', '--error-on-warnings']],
  fast: [npm('test'), npm('check:legacy-names'), npm('check:architecture')],
  hardwareTest: [
    ['node', '--test', 'scripts/hardware-test.test.mjs', '../../../web/editor/esptool-installer.test.mjs'],
    npm('test:hardware', '--', '--help'),
  ],
  native: [npm('test:avatar-dsl:native'), npm('test:avatar-dsl:damage')],
  manifest: [npm('check:manifest')],
  xs: [npm('test:moddable')],
  package: [npm('test:package-mod')],
  smoke: [npm('smoke:lin'), npm('smoke:mini-app:lin')],
  render: [npm('test:avatar-dsl:native:render'), npm('test:avatar-dsl:groups:rotations')],
  web: [web('typecheck'), web('test'), web('check:editor-artifacts'), web('build')],
  wasm: [npm('build:wasm')],
  visual: [web('test:visual'), web('test:i18n-visual')],
  release: [npm('setup:webrtc'), ...releases.map((target) => npm(`build:release:${target}`))],
  editor: [npm('build:editor-tools')],
  gallery: [['node', 'scripts/build-gallery-mods.mjs']],
}
const sdkChecks = new Set([
  'manifest',
  'xs',
  'package',
  'smoke',
  'render',
  'wasm',
  'release',
  'editor',
  'gallery',
  'mod',
])
const fullChecks = Object.keys(checks).filter((name) => name !== 'hardwareTest')

export function parsePushUpdates(input) {
  return input
    .split(/\r?\n/)
    .filter((line) => line.trim())
    .map((line) => {
      const fields = line.trim().split(/\s+/)
      const [localRef, local, remoteRef, remote] = fields
      if (fields.length !== 4 || !oid.test(local) || !oid.test(remote)) {
        throw new Error(`Invalid pre-push ref update: ${line}`)
      }
      if (
        !/^refs\/(heads|tags)\//.test(remoteRef) ||
        local.length !== remote.length ||
        (zero.test(local)
          ? localRef !== '(delete)' || zero.test(remote)
          : !/^(HEAD|refs\/(heads|tags)\/.+)$/.test(localRef) && localRef !== local)
      ) {
        throw new Error('Unsupported pre-push ref update')
      }
      git('check-ref-format', remoteRef)
      if (localRef.startsWith('refs/')) git('check-ref-format', localRef)
      return { localRef, local, remoteRef, remote }
    })
    .filter(({ local, remoteRef }) => !zero.test(local) && remoteRef.startsWith('refs/heads/'))
}

// Only known non-code paths are excluded. API, shared code, toolchain, workflow,
// unknown paths and missing diff bases conservatively select the full suite.
const hardwareTestPaths = new Set([
  'firmware/ports/moddable/scripts/hardware-test.mjs',
  'firmware/ports/moddable/scripts/hardware-test.test.mjs',
  'firmware/ports/moddable/docs/host/hardware-test.md',
  'firmware/ports/moddable/docs/host/hardware-test_ja.md',
])

export function planChecks(
  paths,
  { full = false, hasManifest = () => false, hardwarePackageOnly = false, hasHardwareTest = false } = {},
) {
  const selected = new Set()
  const mods = new Set()
  const add = (...names) => {
    for (const name of names) selected.add(name)
  }
  if (full) add(...fullChecks)
  for (const path of paths) {
    if (
      /^(?:README(?:_ja)?\.md|CODE_OF_CONDUCT(?:_ja)?\.md|CONTRIBUTING\.md|GUIDELINE(?:_ja)?\.md|AGENTS\.md|LICENSE)$/.test(
        path,
      ) ||
      /^(?:case|schematics)\//.test(path) ||
      (/^docs\/.*\.md$/.test(path) && !/^docs\/(?:specs\/|operations\/visual-programming-)/.test(path))
    ) {
      continue
    }
    if (
      hasHardwareTest &&
      (hardwareTestPaths.has(path) ||
        (hardwarePackageOnly && path === 'firmware/ports/moddable/package.json') ||
        ((path === 'firmware/ports/moddable/docs/README.md' || path === 'firmware/ports/moddable/docs/README_ja.md') &&
          paths.some((changed) => hardwareTestPaths.has(changed))))
    ) {
      add('biome', 'fast', 'hardwareTest')
      continue
    }
    if (path.startsWith('web/')) {
      add('web')
      if (!path.startsWith('web/src/')) add('wasm', 'visual')
      continue
    }
    const match = /^firmware\/ports\/moddable\/mods\/examples\/([^/]+)\//.exec(path)
    if (match && !path.includes('/vendor/') && hasManifest(match[1])) {
      add('biome', 'fast', 'manifest', 'xs', 'package', 'editor', 'wasm', 'web', 'gallery')
      mods.add(match[1])
      // Avatar DSL changes also affect host rendering and the native engine.
      if (match[1] === 'avatar-dsl') add(...fullChecks)
      continue
    }
    add(...fullChecks)
  }
  if (hasHardwareTest && fullChecks.every((name) => selected.has(name))) add('hardwareTest')
  const order = [
    'biome',
    'fast',
    'hardwareTest',
    'native',
    'manifest',
    'xs',
    'package',
    'smoke',
    'render',
    'mod',
    'editor',
    'wasm',
    'web',
    'gallery',
    'visual',
    'release',
  ]
  return order
    .filter((name) => selected.has(name) || (name === 'mod' && mods.size > 0))
    .map((name) => ({
      name,
      commands:
        name === 'mod'
          ? [...mods].sort().map((mod) => npm('mod:build', '--', `mods/examples/${mod}/manifest.json`))
          : checks[name],
    }))
}

function git(...args) {
  return execFileSync('git', args, {
    cwd: root,
    encoding: 'utf8',
    maxBuffer: 32 * 1024 * 1024,
    ...(args[0] === 'ls-remote' ? { timeout: 10000, stdio: ['ignore', 'pipe', 'ignore'] } : {}),
  })
}

export function isHardwarePackageAddition(before, after) {
  try {
    const previous = JSON.parse(before)
    const next = JSON.parse(after)
    if (
      Object.hasOwn(previous.scripts, 'test:hardware') ||
      next.scripts['test:hardware'] !== 'node scripts/hardware-test.mjs' ||
      typeof previous.scripts['test:unit'] !== 'string' ||
      typeof next.scripts['test:unit'] !== 'string'
    ) {
      return false
    }
    const token = ' scripts/hardware-test.test.mjs'
    if (previous.scripts['test:unit'].includes(token) || !next.scripts['test:unit'].includes(`${token} `)) {
      return false
    }
    delete next.scripts['test:hardware']
    next.scripts['test:unit'] = next.scripts['test:unit'].replace(`${token} `, ' ')
    return isDeepStrictEqual(previous, next)
  } catch {
    return false
  }
}

function githubRepository(remoteUrl) {
  return /^(?:https:\/\/github\.com\/|git@github\.com:|ssh:\/\/git@github\.com\/)([A-Za-z0-9_.-]+\/[A-Za-z0-9_.-]+?)(?:\.git)?$/.exec(
    remoteUrl ?? '',
  )?.[1]
}

function githubApi(query) {
  return JSON.parse(
    execFileSync('gh', ['api', '--hostname', 'github.com', query], {
      encoding: 'utf8',
      timeout: 10000,
      stdio: ['ignore', 'pipe', 'ignore'],
    }),
  )
}

function githubPullRequests(repo, branch) {
  const owner = repo.split('/')[0]
  return githubApi(`repos/${repo}/pulls?state=open&head=${encodeURIComponent(`${owner}:${branch}`)}&per_page=2`)
}

const targetWorkflowJobs = {
  'build.yml': [
    'changes',
    'test-fast',
    'biome',
    'test-moddable (0)',
    'test-moddable (1)',
    'test-smoke',
    'web-visual',
    'test',
  ],
  'bundle.yml': [
    'Bundle web artifacts',
    ...[...releases, 'm5stack_stopwatch'].map((target) => `Release build (${target})`),
    'build',
  ],
}

function githubTargetRun(repo, workflow, branch, sha) {
  const query = `repos/${repo}/actions/workflows/${workflow}/runs?branch=${encodeURIComponent(branch)}&event=push&head_sha=${sha}&per_page=1`
  const run = githubApi(query).workflow_runs?.[0]
  if (
    run?.status !== 'completed' ||
    run.conclusion !== 'success' ||
    !Number.isSafeInteger(run.id) ||
    !Number.isSafeInteger(run.run_attempt)
  )
    return run
  const jobs = githubApi(`repos/${repo}/actions/runs/${run.id}/attempts/${run.run_attempt}/jobs?per_page=100`).jobs
  return { ...run, jobs }
}

export function verifiedPrScope(
  update,
  remoteUrl,
  runGit = git,
  getPullRequests = githubPullRequests,
  getTargetRun = githubTargetRun,
) {
  const repo = githubRepository(remoteUrl)
  const branch = update.remoteRef?.slice('refs/heads/'.length)
  if (!repo || !branch || !update.remoteRef.startsWith('refs/heads/') || zero.test(update.remote)) return null
  try {
    if (!runGit('rev-list', '--merges', `${update.remote}..${update.local}`).trim()) return null
    const prs = getPullRequests(repo, branch)
    if (!Array.isArray(prs) || prs.length !== 1) return null
    const [pr] = prs
    const sameRepo = (name) => typeof name === 'string' && name.toLowerCase() === repo.toLowerCase()
    if (
      pr.state !== 'open' ||
      !sameRepo(pr.head?.repo?.full_name) ||
      !sameRepo(pr.base?.repo?.full_name) ||
      pr.head.ref !== branch ||
      pr.head.sha !== update.remote ||
      !oid.test(pr.base.sha ?? '') ||
      !['develop', 'main'].includes(pr.base.ref) ||
      pr.base.ref === branch
    ) {
      return null
    }
    const target = `refs/heads/${pr.base.ref}`
    runGit('check-ref-format', target)
    const advertised = runGit('ls-remote', '--exit-code', remoteUrl, target).trim()
    const [targetSha, advertisedRef] = advertised.split('\t')
    if (!oid.test(targetSha ?? '') || advertisedRef !== target) return null
    // GitHub's PR base SHA may lag the target ref. Require target history to contain it.
    runGit('merge-base', '--is-ancestor', pr.base.sha, targetSha)
    runGit('merge-base', '--is-ancestor', update.remote, update.local)
    runGit('merge-base', '--is-ancestor', targetSha, update.local)
    const oldBase = runGit('merge-base', update.remote, targetSha).trim()
    if (!oid.test(oldBase) || oldBase === targetSha) return null
    // Both hosted workflows must have validated the exact target before its changes are omitted.
    for (const [workflow, requiredJobs] of Object.entries(targetWorkflowJobs)) {
      const run = getTargetRun(repo, workflow, pr.base.ref, targetSha)
      if (
        !sameRepo(run?.repository?.full_name) ||
        run.head_branch !== pr.base.ref ||
        run.head_sha !== targetSha ||
        run.event !== 'push' ||
        run.status !== 'completed' ||
        run.conclusion !== 'success' ||
        !Array.isArray(run.jobs) ||
        !requiredJobs.every((name) => {
          const jobs = run.jobs.filter((job) => job.name === name)
          return (
            jobs.length === 1 &&
            jobs[0].head_sha === targetSha &&
            jobs[0].status === 'completed' &&
            jobs[0].conclusion === 'success'
          )
        })
      )
        return null
    }
    return [
      [oldBase, update.remote],
      [targetSha, update.local],
    ]
  } catch {
    return null
  }
}

export function pushPaths(updates, runGit = git, { resolvePrScope } = {}) {
  const paths = new Set()
  let full = false
  let hardwarePackageOnly = true
  for (const update of updates) {
    const { local, remote } = update
    if (local === remote) continue
    if (zero.test(remote)) {
      full = true
      continue
    }
    try {
      // Include old PR changes too: a reversion relative to the base still needs verification.
      const comparisons = resolvePrScope?.(update) ?? [[remote, local]]
      for (const [before, after] of comparisons) {
        const diff = runGit('diff', '--no-renames', '--name-only', '-z', before, after, '--')
        for (const path of diff.split('\0').filter(Boolean)) {
          paths.add(path)
          if (path === 'firmware/ports/moddable/package.json') {
            hardwarePackageOnly &&= isHardwarePackageAddition(
              runGit('show', `${before}:${path}`),
              runGit('show', `${after}:${path}`),
            )
          }
        }
      }
    } catch {
      // The remote may advertise an object absent from a shallow/local clone.
      full = true
    }
  }
  return {
    paths: [...paths],
    full,
    ...(paths.has('firmware/ports/moddable/package.json') && hardwarePackageOnly && !full
      ? { hardwarePackageOnly: true }
      : {}),
  }
}

function ensureCleanHead(updates) {
  const head = git('rev-parse', 'HEAD').trim()
  if (updates.some(({ local }) => local !== head)) {
    throw new Error('Push one checked-out branch at a time; preflight cannot validate another commit from this tree.')
  }
  if (git('status', '--porcelain', '--untracked-files=all', '--ignore-submodules=none').trim()) {
    throw new Error('Commit or stash tracked and untracked changes before running preflight.')
  }
}

function lightChecks({ paths, full }) {
  const { cpp, moddable, web: browser } = scope(paths, full)
  const plan = []
  if (cpp)
    plan.push({
      name: 'cpp',
      commands: [
        [
          'g++',
          '-std=c++20',
          '-fsyntax-only',
          '-Wno-attributes',
          '-I../esp_idf/components/live_peer/include',
          '-I../../abi/include',
          '-I../../sdk/core/include',
          '-I../../core/include',
          '../esp_idf/tests/live_exchange.cpp',
        ],
        [
          'g++',
          '-std=c++17',
          '-Wall',
          '-Wextra',
          '-Werror',
          '-fsyntax-only',
          '../../core/motion/neck_trajectory.cpp',
          '../../core/motion/tests/targets.cpp',
        ],
      ],
    })
  if (moddable)
    plan.push({
      name: 'moddable',
      commands: [
        ['node', 'node_modules/@biomejs/biome/bin/biome', 'ci', '.', '--error-on-warnings'],
        ['node', 'node_modules/typescript/bin/tsc', '-p', 'tsconfig.test.json', '--noEmit'],
        [
          'node',
          '--experimental-strip-types',
          '--test',
          'host/**/*manifest.architecture.ts',
          'host/modules/testing/module-structure.architecture.ts',
          'scripts/lib/module-test-completion.test.mjs',
          'scripts/hardware-test.test.mjs',
          '../../../web/editor/esptool-installer.test.mjs',
        ],
        ['node', 'scripts/hardware-test.mjs', '--help'],
      ],
    })
  if (browser)
    plan.push({
      name: 'web',
      commands: [
        web('typecheck'),
        ['node', '../../../web/check-editor-artifacts.mjs'],
        ['node', '--test', '../../../web/editor/*.test.mjs', '../../../web/gallery-archives.test.mjs'],
      ],
    })
  return plan
}

function runPlan(plan, { dryRun, local }) {
  const env = { ...process.env }
  if (local) {
    // Checks may invoke Git in a dependency checkout outside the pushing worktree.
    for (const key of git('rev-parse', '--local-env-vars').trim().split('\n')) delete env[key]
    for (const key of ['FILTER', 'SHARD_INDEX', 'SHARD_TOTAL']) delete env[`STACKCHAN_MODULE_TEST_${key}`]
  }
  for (const { name, commands } of plan) {
    console.log(`[preflight] ${name}`)
    for (const command of commands) {
      console.log(`  ${command.join(' ')}`)
      if (dryRun) continue
      // CI already sources this environment; local WSL/Linux developers may not.
      const args = sdkChecks.has(name)
        ? [
            'bash',
            '-c',
            'set -e; if [ -z "$MODDABLE" ] && [ -f "$HOME/.local/share/xs-dev-export.sh" ]; then source "$HOME/.local/share/xs-dev-export.sh"; fi; exec "$@"',
            'preflight',
            ...command,
          ]
        : process.platform === 'win32' && command[0] === 'npm'
          ? ['bash', '-c', 'exec "$@"', 'preflight', ...command]
          : command
      const result = spawnSync(args[0], args.slice(1), { cwd: firmware, env, stdio: ['ignore', 'inherit', 'inherit'] })
      if (result.error) throw result.error
      if (result.status !== 0) throw new Error(`${name} failed (${result.signal ?? result.status})`)
    }
  }
}

function hasExampleManifest(mod) {
  return existsSync(join(firmware, 'mods', 'examples', mod, 'manifest.json'))
}

function main() {
  const args = process.argv.slice(2)
  const dryRun = args.includes('--dry-run')
  const mode = args.filter((arg) => arg !== '--dry-run')
  const remoteUrl = mode[0] === '--hook' && mode.length === 3 ? mode.pop() : undefined
  if (remoteUrl !== undefined) mode.pop()
  if (mode.length === 1 && mode[0] === '--pr-mods') {
    const paths = git('diff', '--no-renames', '--name-only', '-z', 'HEAD^1', 'HEAD', '--').split('\0').filter(Boolean)
    const plan = planChecks(paths, { hasManifest: hasExampleManifest })
    runPlan(
      plan.filter(({ name }) => name === 'mod'),
      { dryRun, local: false },
    )
    return
  }
  if (mode[0] === '--check' && mode.length === 2 && Object.hasOwn(checks, mode[1])) {
    const names = mode[1] === 'gallery' ? ['editor', 'wasm', 'web', 'gallery'] : [mode[1]]
    runPlan(
      names.map((name) => ({ name, commands: checks[name] })),
      { dryRun, local: false },
    )
    return
  }
  if (mode.length !== 1 || !['--hook', '--all'].includes(mode[0])) {
    throw new Error(
      'Usage: node firmware/ports/moddable/scripts/preflight.mjs (--hook | --all | --pr-mods | --check NAME) [--dry-run]',
    )
  }
  let selection = { paths: [], full: true }
  const scopedUpdates = []
  let updates = []
  if (mode[0] === '--hook') {
    updates = parsePushUpdates(readFileSync(0, 'utf8'))
    if (updates.length === 0) return
    ensureCleanHead(updates)
    selection = pushPaths(updates, git, {
      resolvePrScope: (update) => {
        const scope = verifiedPrScope(update, remoteUrl)
        if (scope) {
          scopedUpdates.push({ update, scope })
          console.log(`[preflight] Verified PR target ${scope[1][0]} with hosted CI (including old PR changes)`)
        }
        return scope
      },
    })
  } else {
    ensureCleanHead([])
  }
  const light = mode[0] === '--hook' && process.env.STACKCHAN_PREFLIGHT !== 'full'
  if (light && process.env.STACKCHAN_PREFLIGHT && process.env.STACKCHAN_PREFLIGHT !== 'light')
    throw Error('Expected STACKCHAN_PREFLIGHT=light or full')
  const plan = light
    ? lightChecks(selection)
    : planChecks(selection.paths, {
        full: selection.full,
        hardwarePackageOnly: selection.hardwarePackageOnly,
        hasHardwareTest: ['hardware-test.mjs', 'hardware-test.test.mjs'].every((name) =>
          existsSync(join(firmware, 'scripts', name)),
        ),
        hasManifest: hasExampleManifest,
      })
  runPlan(plan, { dryRun, local: true })
  if (!dryRun) ensureCleanHead(updates)
  if (
    !dryRun &&
    scopedUpdates.some(({ update, scope }) => !isDeepStrictEqual(scope, verifiedPrScope(update, remoteUrl)))
  ) {
    throw new Error('Verified PR target or its CI changed during preflight; retry with the current target.')
  }
  console.log(`[preflight] ${plan.length === 0 ? 'No applicable checks' : 'Complete'}`)
}

if (process.argv[1] && import.meta.url === pathToFileURL(process.argv[1]).href) {
  try {
    main()
  } catch (error) {
    console.error(`[preflight] ${error.message}`)
    process.exitCode = 1
  }
}
