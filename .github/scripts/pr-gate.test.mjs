import assert from 'node:assert/strict'
import test from 'node:test'
import { select, verify } from './pr-gate.mjs'

function results(plan) {
  const jobs = { classify: { result: 'success', outputs: { plan: JSON.stringify(plan) } } }
  for (const name of ['tests', 'cores3', 'editor', 'cases', 'schematics', 'release']) {
    jobs[name] = { result: plan[name] ? 'success' : 'skipped' }
  }
  for (const name of ['firmware', 'web', 'build']) jobs[name] = { result: plan.bundle ? 'success' : 'skipped' }
  return jobs
}

test('keep hosted checks for each PR surface', () => {
  for (const [path, expected] of [
    ['docs/guide.md', []],
    ['case/solidcraft/build.py', ['cases']],
    ['schematics/a.kicad_sch', ['bundle', 'schematics']],
    ['web/src/a.ts', ['tests', 'bundle', 'editor']],
    ['firmware/ports/esp_idf/main.cpp', ['tests', 'moddable', 'bundle', 'cores3']],
    ['firmware/ports/moddable/host/main.ts', ['tests', 'moddable', 'bundle']],
    ['firmware/core/expression/avds/a.cpp', ['tests', 'moddable', 'bundle', 'cores3', 'editor']],
    ['new/build.tool', ['tests', 'moddable', 'bundle', 'cores3', 'editor']],
  ]) {
    const plan = select([path], 'develop')
    assert.deepEqual(Object.keys(plan).filter(key => plan[key]).sort(), expected.sort(), path)
    verify(results(plan))
  }
  assert.equal(select(['docs/release-notes/v1.md'], 'main').release, true)
  assert.equal(select(['web/app.ts'], 'main').release, true)
})

test('every required job must succeed and every exclusion must be explicit', () => {
  const plan = select(['unknown', 'case/solidcraft/a', 'schematics/a.kicad_sch'], 'main')
  for (const name of Object.keys(results(plan))) {
    for (const result of ['failure', 'cancelled', 'skipped', 'unknown', undefined]) {
      const jobs = results(plan)
      jobs[name].result = result
      assert.throws(() => verify(jobs), name)
    }
    const jobs = results(plan)
    delete jobs[name]
    assert.throws(() => verify(jobs))
  }
  const docs = results(select(['README.md'], 'develop'))
  docs.tests.result = 'failure'
  assert.throws(() => verify(docs))
  assert.throws(() => verify(results({})))
})
