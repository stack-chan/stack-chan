import { execFileSync } from 'node:child_process'
import { appendFileSync, readFileSync } from 'node:fs'
import { pathToFileURL } from 'node:url'
import { scope } from '../../firmware/ports/moddable/scripts/lib/check-scope.mjs'

export function select(paths, base) {
  const { cpp, moddable, web, cases, schematics } = scope(paths)
  const tests = cpp || moddable || web
  return {
    tests,
    moddable: cpp || moddable,
    bundle: tests || schematics,
    cores3: cpp,
    editor: web,
    cases,
    schematics,
    release: base === 'main' && (tests || paths.some(path => path.startsWith('docs/release-notes/'))),
  }
}

export function verify(jobs) {
  if (jobs.classify?.result !== 'success') throw Error('Classification failed')
  const plan = JSON.parse(jobs.classify.outputs.plan)
  if (typeof plan.moddable !== 'boolean' || (plan.moddable && !plan.tests)) throw Error('Invalid firmware selection')
  for (const job of ['tests', 'cores3', 'editor', 'cases', 'schematics', 'release', 'firmware', 'web', 'build']) {
    const required = plan[['firmware', 'web', 'build'].includes(job) ? 'bundle' : job]
    const expected = required ? 'success' : 'skipped'
    if (typeof required !== 'boolean' || jobs[job]?.result !== expected) {
      throw Error(job + ' expected ' + expected + ', got ' + jobs[job]?.result)
    }
  }
}

if (import.meta.url === pathToFileURL(process.argv[1]).href) {
  if (process.argv[2] === 'select') {
    const { pull_request: pr } = JSON.parse(readFileSync(process.env.GITHUB_EVENT_PATH))
    const git = (...args) => execFileSync('git', args, { encoding: 'utf8', maxBuffer: 32 * 1024 * 1024 })
    if (git('show', '-s', '--format=%P', 'HEAD').trim() !== [pr.base.sha, pr.head.sha].join(' ')) {
      throw Error('Unexpected PR merge parents')
    }
    const paths = git('diff', '--no-renames', '--name-only', '-z', 'HEAD^1', 'HEAD', '--').split('\0').filter(Boolean)
    const plan = select(paths, pr.base.ref)
    console.log(plan)
    appendFileSync(process.env.GITHUB_OUTPUT, 'plan=' + JSON.stringify(plan) + '\n')
  } else if (process.argv[2] === 'verify') verify(JSON.parse(process.env.RESULTS))
  else throw Error('Expected select or verify')
}
