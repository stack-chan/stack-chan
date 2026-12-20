import assert from 'node:assert/strict'
import test from 'node:test'

import { createVisualProject } from './project-format.mjs'
import { createProjectStorage, migrateLegacyProjectState, serializedProjectStateSize } from './project-storage.mjs'

function createFakeIndexedDB(complete = (transaction) => transaction.commit()) {
  const databases = new Map()

  function request(result, upgrade = false) {
    const value = { result, error: null, onsuccess: null, onerror: null, onupgradeneeded: null }
    queueMicrotask(() => {
      if (upgrade) value.onupgradeneeded?.()
      value.onsuccess?.()
    })
    return value
  }

  return {
    open(name) {
      let database = databases.get(name)
      const upgrade = !database
      if (!database) {
        const stores = new Map()
        let tail = Promise.resolve()
        database = {
          objectStoreNames: { contains: (storeName) => stores.has(storeName) },
          createObjectStore: (storeName) => stores.set(storeName, new Map()),
          transaction: (storeName) => {
            const prior = tail
            let settle
            tail = prior.then(
              () =>
                new Promise((resolve) => {
                  settle = resolve
                })
            )
            let changes
            let pendingRequests = 0
            const issue = (action) => {
              const value = { result: undefined, error: null, onsuccess: null, onerror: null }
              pendingRequests += 1
              void prior.then(() => {
                changes ??= new Map(stores.get(storeName))
                value.result = action(changes)
                value.onsuccess?.()
                pendingRequests -= 1
                if (!pendingRequests) complete(transaction)
              })
              return value
            }
            const transaction = {
              objectStore: () => ({
                get: (key) => issue((store) => store.get(key)),
                put: (value, key) => issue((store) => store.set(key, structuredClone(value))),
                delete: (key) => issue((store) => store.delete(key)),
              }),
              commit() {
                stores.set(storeName, changes)
                settle()
                transaction.oncomplete?.()
              },
              abort(error) {
                settle()
                transaction.error = error
                transaction.onabort?.()
              },
            }
            return transaction
          },
          seed: (storeName, key, value) => stores.get(storeName).set(key, structuredClone(value)),
          close() {},
        }
        databases.set(name, database)
      }
      return request(database, upgrade)
    },
    seed(name, storeName, key, value) {
      const database = databases.get(name)
      database.seed(storeName, key, value)
    },
  }
}

const workspace = { blocks: { languageVersion: 0, blocks: [] } }

test('a write remains pending until commit and rejects an abort after request success', async () => {
  let transaction
  const indexedDB = createFakeIndexedDB((value) => {
    transaction = value
  })
  const storage = createProjectStorage({ indexedDB, databaseName: 'commit-test' })
  const project = createVisualProject({ workspace })
  let finished = false
  const saving = storage.saveState({ currentProject: project, projects: [project] }, null).then(() => {
    finished = true
  })
  await new Promise((resolve) => setTimeout(resolve, 0))
  assert.equal(finished, false)
  transaction.abort(new Error('transaction aborted'))
  await assert.rejects(saving, /transaction aborted/)
  const retry = storage.saveState({ currentProject: project, projects: [project] }, null)
  await new Promise((resolve) => setTimeout(resolve, 0))
  transaction.commit()
  assert.equal(await retry, 1)
})

test('IndexedDB storage keeps the current project, recent projects, and recovery data', async () => {
  const indexedDB = createFakeIndexedDB()
  const project = createVisualProject({ name: '保存確認', workspace })
  const first = createProjectStorage({ indexedDB, databaseName: 'project-test' })
  assert.equal(await first.saveState({ currentProject: project, projects: [project] }, null), 1)
  await first.saveRecovery({ version: 1, capturedAt: '2026-07-14T00:00:00Z', error: 'broken', raw: '{' })

  const second = createProjectStorage({ indexedDB, databaseName: 'project-test' })
  const state = await second.loadState()
  assert.equal(state.revision, 1)
  assert.equal(state.currentProject.name, '保存確認')
  assert.equal(state.projects.length, 1)
  assert.equal((await second.loadRecovery()).raw, '{')

  await second.clearRecovery()
  assert.equal(await second.loadRecovery(), null)
})

test('legacy localStorage records migrate into the versioned state', () => {
  const project = createVisualProject({ name: '旧保存', workspace })
  const state = migrateLegacyProjectState(JSON.stringify(project), JSON.stringify({ version: 1, projects: [project] }))
  assert.equal(state.currentProject.name, '旧保存')
  assert.equal(state.projects[0].name, '旧保存')
})

test('only one tab can write a revision and the other tab cannot roll back the scene or library', async () => {
  const indexedDB = createFakeIndexedDB()
  const first = createProjectStorage({ indexedDB })
  const second = createProjectStorage({ indexedDB })
  const source = createVisualProject({ name: 'Before', workspace })
  await first.saveState({ currentProject: source, projects: [source] }, null)
  const basis = await second.loadState()
  const latest = {
    ...source,
    name: 'Latest',
    scenes: [{ id: 'reading', name: 'Reading', draft: { durationMs: 1000, cues: [] } }],
  }
  const extra = createVisualProject({ name: 'Another saved project', workspace })
  const results = await Promise.allSettled([
    first.saveState({ currentProject: latest, projects: [latest, extra] }, basis.revision),
    second.saveState({ ...basis, currentProject: { ...source, name: 'Stale rename' } }, basis.revision),
  ])
  const winner = results.findIndex(({ status }) => status === 'fulfilled')
  const loser = results.find(({ status }) => status === 'rejected')
  assert.notEqual(winner, -1)
  assert.equal(loser?.reason.code, 'project-save-conflict')
  const saved = await second.loadState()
  assert.equal(saved.currentProject.name, winner === 0 ? 'Latest' : 'Stale rename')
  assert.deepEqual(saved.currentProject.scenes, winner === 0 ? latest.scenes : undefined)
  assert.deepEqual(
    saved.projects.map(({ id }) => id),
    winner === 0 ? [source.id, extra.id] : [source.id]
  )
  if (winner !== 0) {
    await first.saveState({ currentProject: latest, projects: [latest, extra] }, saved.revision)
    await assert.rejects(second.saveState(basis, saved.revision), { code: 'project-save-conflict' })
    assert.deepEqual((await second.loadState()).currentProject.scenes, latest.scenes)
  }
})

test('a revisionless record upgrades without losing its current project or library', async () => {
  const indexedDB = createFakeIndexedDB()
  const storage = createProjectStorage({ indexedDB })
  await storage.loadState()
  const original = createVisualProject({ workspace })
  const other = createVisualProject({ workspace })
  indexedDB.seed('stackchan-visual-projects', 'project-state', 'current', {
    version: 1,
    currentProject: original,
    projects: [original, other],
  })
  const snapshot = await storage.loadState()
  assert.equal(snapshot.revision, 0)
  assert.equal(await storage.saveState(snapshot, snapshot.revision), 1)
  assert.deepEqual(
    (await storage.loadState()).projects.map(({ id }) => id),
    [original.id, other.id]
  )
})

test('disabled Web Storage getters leave IndexedDB available and fall back to isolated memory without it', async () => {
  const names = ['localStorage', 'sessionStorage']
  const descriptors = names.map((name) => Object.getOwnPropertyDescriptor(globalThis, name))
  let reads = 0
  try {
    for (const name of names) {
      Object.defineProperty(globalThis, name, {
        configurable: true,
        get() {
          reads += 1
          throw new DOMException('Storage blocked', 'SecurityError')
        },
      })
    }
    const disk = createProjectStorage({ indexedDB: createFakeIndexedDB() })
    assert.equal(await disk.loadState(), null)
    assert.equal(reads, 0)
    const memory = createProjectStorage({ indexedDB: null })
    const otherTab = createProjectStorage({ indexedDB: null })
    assert.equal(memory.kind, 'memory')
    const project = createVisualProject({ workspace })
    const state = { currentProject: project, projects: [project] }
    assert.equal(await memory.saveState(state, null), 1)
    await assert.rejects(memory.saveState(state, null), { code: 'project-save-conflict' })
    assert.equal((await memory.loadState()).currentProject.id, project.id)
    assert.equal(await otherTab.loadState(), null)
  } finally {
    names.forEach((name, index) => {
      if (descriptors[index]) Object.defineProperty(globalThis, name, descriptors[index])
      else delete globalThis[name]
    })
  }
})

test('shared fallback saves recheck the revision inside the cross-tab lock', async () => {
  const values = new Map()
  const localStorage = { getItem: (key) => values.get(key) ?? null, setItem: (key, value) => values.set(key, value) }
  let tail = Promise.resolve()
  const locks = {
    request(_name, operation) {
      const result = tail.then(operation)
      tail = result.catch(() => {})
      return result
    },
  }
  const first = createProjectStorage({ indexedDB: null, localStorage, locks })
  const second = createProjectStorage({ indexedDB: null, localStorage, locks })
  const project = createVisualProject({ workspace })
  const state = { currentProject: project, projects: [project] }
  const firstSave = first.saveState(state, null)
  const secondSave = second.saveState(state, null)
  assert.equal(await firstSave, 1)
  await assert.rejects(secondSave, { code: 'project-save-conflict' })
  assert.equal((await second.loadState()).currentProject.id, project.id)
})

test('storage accepts state larger than typical localStorage quota without serializing it there', async () => {
  const indexedDB = createFakeIndexedDB()
  const data = 'a'.repeat(6 * 1024 * 1024)
  const project = createVisualProject({
    workspace,
    assets: [
      { path: 'assets/a.txt', encoding: 'utf8', data: data.slice(0, 2 * 1024 * 1024) },
      { path: 'assets/b.txt', encoding: 'utf8', data: data.slice(0, 2 * 1024 * 1024) },
      { path: 'assets/c.txt', encoding: 'utf8', data: data.slice(0, 2 * 1024 * 1024) },
    ],
  })
  const state = { currentProject: project, projects: [project] }
  assert.ok(serializedProjectStateSize(state) > 10 * 1024 * 1024)

  const storage = createProjectStorage({ indexedDB, databaseName: 'large-project-test' })
  await storage.saveState(state, null)
  assert.equal((await storage.loadState()).currentProject.assets.length, 3)
})

test('corrupt IndexedDB state is retained as an exportable recovery record', async () => {
  const indexedDB = createFakeIndexedDB()
  const storage = createProjectStorage({ indexedDB, databaseName: 'corrupt-project-test' })
  const project = createVisualProject({ workspace })
  await storage.saveState({ currentProject: project, projects: [project] }, null)
  indexedDB.seed('corrupt-project-test', 'project-state', 'current', {
    version: 1,
    currentProject: { format: 'corrupt' },
    projects: [],
  })

  await assert.rejects(storage.loadState(), /未対応のプロジェクト形式/)
  const recovery = await storage.loadRecovery()
  assert.match(recovery.raw, /"format": "corrupt"/)
  assert.match(recovery.error, /未対応のプロジェクト形式/)
})
