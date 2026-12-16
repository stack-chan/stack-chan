import { spawnSync } from 'node:child_process'
import { createHash } from 'node:crypto'
import { existsSync, mkdirSync, readFileSync } from 'node:fs'
import path from 'node:path'

/** Only initialize and patch generated checkouts, never a caller's source tree. */
export function prepareGitDependency(destination, repository, revision, patch) {
  const directory = patch
    ? path.join(destination, createHash('sha256').update(revision).update(readFileSync(patch)).digest('hex'))
    : destination
  if (!existsSync(path.join(directory, '.git'))) {
    mkdirSync(directory, { recursive: true })
    git(directory, ['init', '--quiet'])
    git(directory, ['config', 'core.autocrlf', 'false'])
  }
  if (git(directory, ['rev-parse', '--verify', 'HEAD'], false) !== revision) {
    git(directory, ['fetch', '--depth=1', repository, revision])
    git(directory, ['checkout', '--detach', '--quiet', revision])
  }
  if (patch) {
    if (git(directory, ['diff', '--quiet'], false) === undefined)
      throw new Error(`Modified dependency at ${directory}. Run npm run clean before rebuilding.`)
    if (git(directory, ['apply', '--cached', '--reverse', '--check', patch], false) === undefined)
      git(directory, ['apply', '--index', patch])
  }
  return directory
}

function git(directory, args, required = true) {
  const result = spawnSync('git', ['-C', directory, ...args], { encoding: 'utf8' })
  if (result.error || result.status !== 0) {
    if (!required) return undefined
    throw new Error(`Dependency git ${args[0]} failed: ${result.error?.message ?? result.stderr.trim()}`)
  }
  return result.stdout.trim()
}
