import type { FindHubSession, FindHubSnapshot, ModFindHubCapability } from 'find-hub-types'
import { type AsyncResult, err, ok, type Result } from 'stackchan-result'

export type FindHubViewState = Readonly<{
  available: boolean
  deviceId: string
  shortDeviceId: string
  statusText: string
  radioActive: boolean
  ringing: boolean
  identifyConfirming: boolean
  provisioned: boolean
  ownerRecordLocked: boolean
}>

export type ModOperationError = Extract<ReturnType<FindHubSession['close']>, { ok: false }>['error']

type Dependencies = Readonly<{
  findHub: ModFindHubCapability
  playLocalTone(hz: number, durationMs: number): AsyncResult<void, ModOperationError>
  now(): number
  log: { warn(message: string): void }
  onViewChanged(view: FindHubViewState): void
}>

type ViewResult = Result<FindHubViewState, ModOperationError>

export function createFindHubWorkflow({ findHub, playLocalTone, now, log, onViewChanged }: Dependencies) {
  const { deviceId } = findHub
  const shortDeviceId = deviceId.slice(0, 8)
  let session: FindHubSession | undefined
  let unsubscribe: (() => void) | undefined
  let starting: AsyncResult<FindHubViewState, ModOperationError> | undefined
  let closed = false
  let snapshot: FindHubSnapshot | undefined
  let confirmIdentifyUntil: number | undefined
  let localToneActive = false

  const sessionClosed = () => err<ModOperationError>({ code: 'context-closed', message: 'Find Hub session is closed' })

  function getViewState(): FindHubViewState {
    const identifyConfirming = confirmIdentifyUntil !== undefined && now() < confirmIdentifyUntil
    return {
      available: session !== undefined,
      deviceId,
      shortDeviceId,
      statusText: identifyConfirming
        ? 'Hold Identify again within 10s'
        : (snapshot?.statusText ?? 'Find Hub unavailable'),
      radioActive: snapshot !== undefined && snapshot.radioState !== 'off' && snapshot.radioState !== 'fault',
      ringing: localToneActive || (snapshot !== undefined && snapshot.ringing !== 'none'),
      identifyConfirming,
      provisioned: snapshot?.provisioned ?? false,
      ownerRecordLocked: snapshot?.ownerRecordLocked ?? false,
    }
  }

  function publish(): FindHubViewState {
    const view = getViewState()
    onViewChanged(view)
    return view
  }

  function updateSnapshot(next: FindHubSnapshot) {
    if (snapshot === next) return
    snapshot = next
    if (!next.provisioned || next.radioState === 'off' || next.radioState === 'fault') confirmIdentifyUntil = undefined
    publish()
  }

  async function open(): AsyncResult<FindHubViewState, ModOperationError> {
    const opened = await findHub.open()
    if (!opened.ok && 'error' in opened) return opened
    if (closed) {
      if (!opened.value.close().ok) log.warn('[find_hub] Could not close session after startup')
      return sessionClosed()
    }
    session = opened.value
    unsubscribe = session.subscribe(updateSnapshot)
    snapshot = session.getSnapshot()
    return ok(publish())
  }

  function apply(result: Result<FindHubSnapshot, ModOperationError>): ViewResult {
    if (result.ok === false) return result
    updateSnapshot(result.value)
    return ok(getViewState())
  }

  return {
    async start(): AsyncResult<FindHubViewState, ModOperationError> {
      if (closed) return sessionClosed()
      if (session) return ok(getViewState())
      starting ??= open().finally(() => {
        starting = undefined
      })
      return starting
    },
    toggleRadio(): ViewResult {
      if (!session) return sessionClosed()
      return apply(getViewState().radioActive ? session.disableRadio() : session.enableRadio())
    },
    async toggleSound(): AsyncResult<FindHubViewState, ModOperationError> {
      if (!session) return sessionClosed()
      if (getViewState().ringing) return apply(session.stopSound())
      localToneActive = true
      publish()
      let played: Result<void, ModOperationError>
      try {
        played = await playLocalTone(1500, 1000)
      } finally {
        localToneActive = false
        if (session) publish()
      }
      if (!session) return sessionClosed()
      return played.ok === false ? played : ok(getViewState())
    },
    pressIdentify(): ViewResult {
      if (!session) return sessionClosed()
      const time = now()
      if (confirmIdentifyUntil === undefined || time >= confirmIdentifyUntil) {
        confirmIdentifyUntil = time + 10000
        return ok(publish())
      }
      confirmIdentifyUntil = undefined
      const previous = snapshot
      const result = apply(session.allowIdentify())
      if (snapshot === previous) publish()
      return result
    },
    pressKeyRecovery(): ViewResult {
      if (!session) return sessionClosed()
      return apply(session.allowKeyRecovery())
    },
    pressEraseOwner(): ViewResult {
      if (!session) return sessionClosed()
      return apply(session.eraseOwner())
    },
    getViewState,
    close(): Result<void, ModOperationError> {
      closed = true
      const closing = session
      session = undefined
      snapshot = undefined
      confirmIdentifyUntil = undefined
      localToneActive = false
      unsubscribe?.()
      unsubscribe = undefined
      return closing?.close() ?? ok(undefined)
    },
  }
}
