import { parseVisualProject, serializeVisualProject } from './project-format.mjs'
import { parseProjectLibrary, serializeProjectLibrary } from './project-library.mjs'

const DEFAULT_DATABASE_NAME = 'stackchan-visual-projects'
const DEFAULT_STORE_NAME = 'project-state'
const DATABASE_VERSION = 2
const STATE_KEY = 'current'
const RECOVERY_KEY = 'recovery'

class ProjectSaveConflict extends Error {
  code = 'project-save-conflict'

  constructor() {
    super('The stored projects changed before this save could commit.')
  }
}

function requestAsPromise(request) {
  return new Promise((resolve, reject) => {
    request.onsuccess = () => resolve(request.result)
    request.onerror = () => reject(request.error)
  })
}

function openDatabase({ indexedDB, databaseName, storeName }) {
  return new Promise((resolve, reject) => {
    // Older open tabs used blind writes. Their version-1 opens must fail after upgrading.
    const request = indexedDB.open(databaseName, DATABASE_VERSION)
    request.onupgradeneeded = () => {
      if (!request.result.objectStoreNames.contains(storeName)) request.result.createObjectStore(storeName)
    }
    request.onsuccess = () => resolve(request.result)
    request.onerror = () => reject(request.error)
  })
}

function normalizeState({ currentProject, projects = [], revision = 0 } = {}) {
  if (!currentProject) return null
  if (!Number.isSafeInteger(revision) || revision < 0) throw new TypeError('Invalid project storage revision')
  return {
    version: 1,
    revision,
    currentProject: parseVisualProject(
      typeof currentProject === 'string' ? currentProject : JSON.stringify(currentProject)
    ),
    projects: parseProjectLibrary(typeof projects === 'string' ? projects : serializeProjectLibrary(projects)),
  }
}

function storedState(record) {
  if (record == null) return null
  const state = normalizeState(record)
  if (!state) throw new TypeError('Missing project storage state')
  return state
}

function stateForSave(current, state, expectedRevision) {
  if (!state) throw new TypeError('Missing project storage state')
  // Records already saved by the editor predate revisions and start at zero.
  const revision = current == null ? null : (current.revision ?? 0)
  if (revision !== expectedRevision) throw new ProjectSaveConflict()
  if (!Number.isSafeInteger((revision ?? 0) + 1)) throw new TypeError('Invalid project storage revision')
  return { ...state, revision: (revision ?? 0) + 1 }
}

function normalizeRecovery(record) {
  if (!record || record.version !== 1) return null
  return {
    version: 1,
    capturedAt: String(record.capturedAt ?? ''),
    error: String(record.error ?? ''),
    raw: String(record.raw ?? ''),
  }
}

function recoveryForCorruptState(record, error) {
  let raw
  try {
    raw = JSON.stringify(record, null, 2)
  } catch {
    raw = String(record)
  }
  return {
    version: 1,
    capturedAt: new Date().toISOString(),
    error: String(error?.message ?? error),
    raw,
  }
}

function createMemoryStorage() {
  let state = null
  let recovery = null
  return {
    kind: 'memory',
    async loadState() {
      return state ? structuredClone(state) : null
    },
    async saveState(value, expectedRevision) {
      state = stateForSave(state, normalizeState(value), expectedRevision)
      return state.revision
    },
    async loadRecovery() {
      return recovery ? structuredClone(recovery) : null
    },
    async saveRecovery(value) {
      recovery = normalizeRecovery(value)
    },
    async clearRecovery() {
      recovery = null
    },
  }
}

function createFallbackStorage({ databaseName, storeName, localStorage, sessionStorage, locks }) {
  const shared = Boolean(localStorage && locks?.request)
  const storage = shared ? localStorage : sessionStorage
  if (!storage) return createMemoryStorage()
  const key = `${databaseName}/${storeName}/${STATE_KEY}`
  const recoveryKey = `${databaseName}/${storeName}/${RECOVERY_KEY}`
  const read = () => JSON.parse(storage.getItem(key))
  return {
    kind: shared ? 'localStorage' : 'sessionStorage',
    async loadState() {
      return storedState(read())
    },
    async saveState(value, expectedRevision) {
      const state = normalizeState(value)
      const save = () => {
        const next = stateForSave(read(), state, expectedRevision)
        storage.setItem(key, JSON.stringify(next))
        return next.revision
      }
      return shared ? locks.request(key, save) : save()
    },
    async loadRecovery() {
      return normalizeRecovery(JSON.parse(storage.getItem(recoveryKey)))
    },
    async saveRecovery(value) {
      storage.setItem(recoveryKey, JSON.stringify(normalizeRecovery(value)))
    },
    async clearRecovery() {
      storage.removeItem(recoveryKey)
    },
  }
}

function webStorage(name) {
  try {
    return globalThis[name]
  } catch {
    return undefined
  }
}

export function createProjectStorage({
  indexedDB = globalThis.indexedDB,
  databaseName = DEFAULT_DATABASE_NAME,
  storeName = DEFAULT_STORE_NAME,
  localStorage,
  sessionStorage,
  locks = globalThis.navigator?.locks,
} = {}) {
  if (!indexedDB?.open) {
    return createFallbackStorage({
      databaseName,
      storeName,
      localStorage: localStorage === undefined ? webStorage('localStorage') : localStorage,
      sessionStorage: sessionStorage === undefined ? webStorage('sessionStorage') : sessionStorage,
      locks,
    })
  }

  async function withStore(mode, action) {
    const database = await openDatabase({ indexedDB, databaseName, storeName })
    try {
      const transaction = database.transaction(storeName, mode)
      const committed = new Promise((resolve, reject) => {
        transaction.oncomplete = resolve
        transaction.onabort = () => reject(transaction.error ?? new Error('Project storage transaction aborted'))
        transaction.onerror = () => reject(transaction.error ?? new Error('Project storage transaction failed'))
      })
      const [result] = await Promise.all([action(transaction.objectStore(storeName)), committed])
      return result
    } finally {
      database.close?.()
    }
  }

  return {
    kind: 'indexedDB',
    async loadState() {
      const record = await withStore('readonly', (store) => requestAsPromise(store.get(STATE_KEY)))
      try {
        return storedState(record)
      } catch (error) {
        const recovery = recoveryForCorruptState(record, error)
        try {
          await withStore('readwrite', (store) => requestAsPromise(store.put(recovery, RECOVERY_KEY)))
        } catch {
          // Preserve the original normalization error. The corrupt state stays
          // untouched in IndexedDB even if the separate recovery write fails.
        }
        throw error
      }
    },
    async saveState(value, expectedRevision) {
      const state = normalizeState(value)
      return withStore(
        'readwrite',
        (store) =>
          new Promise((resolve, reject) => {
            const request = store.get(STATE_KEY)
            request.onerror = () => reject(request.error)
            request.onsuccess = () => {
              try {
                const next = stateForSave(request.result, state, expectedRevision)
                // Start the write from the read callback while this transaction is active.
                requestAsPromise(store.put(next, STATE_KEY)).then(() => resolve(next.revision), reject)
              } catch (error) {
                reject(error)
              }
            }
          })
      )
    },
    async loadRecovery() {
      const record = await withStore('readonly', (store) => requestAsPromise(store.get(RECOVERY_KEY)))
      return normalizeRecovery(record)
    },
    async saveRecovery(value) {
      const recovery = normalizeRecovery(value)
      await withStore('readwrite', (store) => requestAsPromise(store.put(recovery, RECOVERY_KEY)))
    },
    async clearRecovery() {
      await withStore('readwrite', (store) => requestAsPromise(store.delete(RECOVERY_KEY)))
    },
  }
}

export function migrateLegacyProjectState(currentProjectText, libraryText) {
  if (!currentProjectText) return null
  return normalizeState({
    currentProject: parseVisualProject(currentProjectText),
    projects: parseProjectLibrary(libraryText),
  })
}

export function serializedProjectStateSize(state) {
  if (!state) return 0
  return new TextEncoder().encode(
    JSON.stringify({
      currentProject: serializeVisualProject(state.currentProject),
      projects: serializeProjectLibrary(state.projects),
    })
  ).length
}
