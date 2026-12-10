import { execFileSync, spawnSync } from 'node:child_process'
import { existsSync, readFileSync } from 'node:fs'
import { join, win32 } from 'node:path'
import { fileURLToPath, pathToFileURL } from 'node:url'

const root = fileURLToPath(new URL('../../', import.meta.url))
const firmware = join(root, 'firmware')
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
const web = (script) => ['npm', '--prefix', '../web', 'run', script]
const checks = {
  biome: [['npx', 'biome', 'ci', '.', '--error-on-warnings']],
  fast: [npm('test'), npm('check:legacy-names'), npm('check:architecture')],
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
const fullChecks = Object.keys(checks)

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
      return { localRef, local, remoteRef, remote }
    })
    .filter(({ local, remoteRef }) => !zero.test(local) && remoteRef.startsWith('refs/heads/'))
}

// Only known non-code paths are excluded. API, shared code, toolchain, workflow,
// unknown paths and missing diff bases conservatively select the full suite.
export function planChecks(paths, { full = false, hasManifest = () => false } = {}) {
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
    if (path.startsWith('web/')) {
      add('web')
      if (!path.startsWith('web/src/')) add('wasm', 'visual')
      continue
    }
    const match = /^firmware\/mods\/examples\/([^/]+)\//.exec(path)
    if (match && !path.includes('/vendor/') && hasManifest(match[1])) {
      add('biome', 'fast', 'manifest', 'xs', 'package', 'editor', 'wasm', 'web', 'gallery')
      mods.add(match[1])
      // Avatar DSL changes also affect host rendering and the native engine.
      if (match[1] === 'avatar-dsl') add(...fullChecks)
      continue
    }
    add(...fullChecks)
  }
  const order = [
    'biome',
    'fast',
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
  return execFileSync('git', args, { cwd: root, encoding: 'utf8', maxBuffer: 32 * 1024 * 1024 })
}

export function pushPaths(updates, runGit = git) {
  const paths = new Set()
  let full = false
  for (const { local, remote } of updates) {
    if (local === remote) continue
    if (zero.test(remote)) {
      full = true
      continue
    }
    try {
      const diff = runGit('diff', '--no-renames', '--name-only', '-z', remote, local, '--')
      for (const path of diff.split('\0').filter(Boolean)) paths.add(path)
    } catch {
      // The remote may advertise an object absent from a shallow/local clone.
      full = true
    }
  }
  return { paths: [...paths], full }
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

export function spawnArgs(command, platform = process.platform, execPath = process.execPath) {
  const [name, ...args] = command
  if (platform === 'win32' && (name === 'npm' || name === 'npx')) {
    return [execPath, win32.join(win32.dirname(execPath), 'node_modules', 'npm', 'bin', `${name}-cli.js`), ...args]
  }
  return command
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
        : spawnArgs(command)
      const result = spawnSync(args[0], args.slice(1), { cwd: firmware, env, stdio: ['ignore', 'inherit', 'inherit'] })
      if (result.error) throw result.error
      if (result.status !== 0) throw new Error(`${name} failed (${result.signal ?? result.status})`)
    }
  }
}

function main() {
  const args = process.argv.slice(2)
  const dryRun = args.includes('--dry-run')
  const mode = args.filter((arg) => arg !== '--dry-run')
  if (mode[0] === '--check' && mode.length === 2 && Object.hasOwn(checks, mode[1])) {
    const names = mode[1] === 'gallery' ? ['editor', 'wasm', 'web', 'gallery'] : [mode[1]]
    runPlan(
      names.map((name) => ({ name, commands: checks[name] })),
      { dryRun, local: false },
    )
    return
  }
  if (mode.length !== 1 || !['--hook', '--all'].includes(mode[0])) {
    throw new Error('Usage: node firmware/scripts/preflight.mjs (--hook | --all | --check NAME) [--dry-run]')
  }
  let selection = { paths: [], full: true }
  if (mode[0] === '--hook') {
    const updates = parsePushUpdates(readFileSync(0, 'utf8'))
    if (updates.length === 0) return
    ensureCleanHead(updates)
    selection = pushPaths(updates)
  } else {
    ensureCleanHead([])
  }
  const plan = planChecks(selection.paths, {
    full: selection.full,
    hasManifest: (mod) => existsSync(join(firmware, 'mods', 'examples', mod, 'manifest.json')),
  })
  runPlan(plan, { dryRun, local: true })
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
