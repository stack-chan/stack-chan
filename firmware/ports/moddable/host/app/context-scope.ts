import type { CloseHandler } from 'owned-resources'
import type { Scene } from 'stackchan/scene'
import type { TTS } from 'stackchan/voice/contracts'
import { createVoiceScope, deferred, requireActive } from 'stackchan/voice/scope'
import { type AsyncResult, err, ok, type Result } from 'stackchan-result'
import type {
  AudioCapability,
  ConversationCapability,
  InputCapability,
  LifecycleCapability,
  ModOperationError,
  MotionCapability,
  PreparedConversation,
  StackchanContext,
} from './capabilities.js'
import type { RuntimeCameraCapability } from './runtime-camera.js'

type LifecycleStateEntry = {
  rollback(): boolean
  failure?: { cause: unknown }
}

let lifecycleState: WeakMap<LifecycleCapability, LifecycleStateEntry> | undefined

function getLifecycleState(): WeakMap<LifecycleCapability, LifecycleStateEntry> {
  if (!lifecycleState) lifecycleState = new WeakMap()
  return lifecycleState
}

export function rollbackContext(lifecycle: LifecycleCapability): boolean {
  return lifecycleState?.get(lifecycle)?.rollback() ?? false
}

export function lifecycleFailure(lifecycle: LifecycleCapability, fallbackMessage: string): unknown {
  const failure = lifecycleState?.get(lifecycle)?.failure
  return failure ? failure.cause : new Error(fallbackMessage)
}

export function errorMessage(cause: unknown, fallback: string): string {
  try {
    if (cause == null || typeof cause === 'symbol') return fallback
    if (cause instanceof Error) {
      const message = cause.message
      return typeof message === 'string' && message.length > 0 ? message : fallback
    }
    return String(cause)
  } catch {
    return fallback
  }
}

export function createContextLifecycle(beforeDrain?: CloseHandler, afterDrain?: () => void) {
  const cancellation = createVoiceScope()
  const handlers: CloseHandler[] = []
  let closing: ReturnType<LifecycleCapability['close']> | undefined
  let drained = false
  const state = {
    rollback() {
      startClose()
      return drained
    },
    failure: undefined as { cause: unknown } | undefined,
  }

  const register = (cleanup: CloseHandler) => {
    const entry = () => cleanup()
    if (drained) {
      void Promise.resolve()
        .then(entry)
        .catch((error) => {
          if (typeof trace === 'function') trace(`[lifecycle] late cleanup failed: ${String(error)}\n`)
        })
    } else {
      handlers.push(entry)
    }
    return () => {
      const index = handlers.indexOf(entry)
      if (index >= 0) handlers.splice(index, 1)
    }
  }

  async function drain(): ReturnType<LifecycleCapability['close']> {
    try {
      const pending = beforeDrain?.()
      if (pending && typeof pending.then === 'function') await pending
    } catch (cause) {
      state.failure = { cause }
    }
    while (handlers.length) {
      try {
        const pending = handlers.pop()?.()
        if (pending && typeof pending.then === 'function') await pending
      } catch (cause) {
        state.failure ??= { cause }
      }
    }
    drained = true
    cancellation.dispose()
    afterDrain?.()
    if (!state.failure) return ok(undefined)
    return err({ code: 'lifecycle-failed', message: errorMessage(state.failure.cause, 'context shutdown failed') })
  }

  function startClose(): ReturnType<LifecycleCapability['close']> {
    if (!closing) {
      const completion = deferred<Result<void, ModOperationError>>()
      closing = completion.promise
      cancellation.abort()
      void drain().then(completion.resolve)
    }
    return closing
  }

  const lifecycle: LifecycleCapability = {
    get closed() {
      return cancellation.signal.aborted
    },
    signal: cancellation.signal,
    onClose(cleanup) {
      register(cleanup)
    },
    close: startClose,
  }
  getLifecycleState().set(lifecycle, state)
  return { lifecycle, register }
}

type CloseResult = Result<unknown, { code: string }>
type CloseHandle = {
  close: ((...args: never[]) => void) | ((...args: never[]) => CloseResult | Promise<CloseResult>)
}
type CloseOutcome = Awaited<ReturnType<CloseHandle['close']>>
type LifecycleChildren = Set<LifecycleCapability>
const inactiveDisposable: Disposable = Object.freeze({ [Symbol.dispose]() {} })

function checkCleanup(result: CloseOutcome) {
  if (result && result.ok === false) {
    const { error } = result
    throw new Error('message' in error ? String(error.message) : error.code)
  }
}

export async function closeContextChildren(children: LifecycleChildren): Promise<void> {
  const results = await Promise.all([...children].reverse().map((child) => child.close()))
  for (const result of results) checkCleanup(result)
}

type SetTorque = MotionCapability['setTorque']

export function createTorqueHolds(setTorque: SetTorque) {
  const owners = new Set<object>()
  let pending = Promise.resolve()
  return (owner: object, enabled: boolean, forceRelease = false, closing = false): ReturnType<SetTorque> => {
    const result = pending.then(async () => {
      if (enabled) {
        owners.add(owner)
        return setTorque(true)
      }
      const held = owners.has(owner)
      if (owners.size > Number(held) || (!held && !forceRelease)) {
        owners.delete(owner)
        return ok(undefined)
      }
      if (closing) owners.delete(owner)
      const released = await setTorque(false)
      if (released.ok === true) owners.delete(owner)
      return released
    })
    pending = result.then(
      () => {},
      () => {},
    )
    return result
  }
}

const fallbackTorqueHolds = new WeakMap<MotionCapability, ReturnType<typeof createTorqueHolds>>()

function torqueHoldsFor(motion: MotionCapability) {
  let holds = fallbackTorqueHolds.get(motion)
  if (!holds) {
    holds = createTorqueHolds(motion.setTorque.bind(motion))
    fallbackTorqueHolds.set(motion, holds)
  }
  return holds
}

type TouchPanel = NonNullable<InputCapability['touchPanel']>
type TouchHandler = NonNullable<TouchPanel['onEvent']>
const touchFallbacks = new WeakMap<TouchPanel, (listener: TouchHandler) => () => void>()

function subscribeTouch(panel: TouchPanel, listener: TouchHandler) {
  if (panel.subscribe) return panel.subscribe(listener)
  let subscribe = touchFallbacks.get(panel)
  if (!subscribe) {
    const handlers = new Set<TouchHandler>()
    const previous = panel.onEvent
    const dispatch: TouchHandler = (event) => {
      const snapshot = Array.from(handlers)
      previous?.call(panel, event)
      for (const handler of snapshot) {
        if (handlers.has(handler)) handler(event)
      }
    }
    subscribe = (handler) => {
      handlers.add(handler)
      return () => {
        if (handlers.delete(handler) && handlers.size === 0) {
          touchFallbacks.delete(panel)
          if (panel.onEvent === dispatch) panel.onEvent = previous
        }
      }
    }
    panel.onEvent = dispatch
    touchFallbacks.set(panel, subscribe)
  }
  return subscribe(listener)
}

// A MOD may retain a TTS and open it directly, outside CascadedConversation.
// Bind each synthesis to both its caller and the context which issued the TTS.
export function scopeSpeechTTS(tts: TTS, lifecycle: LifecycleCapability): TTS {
  return {
    capabilities: tts.capabilities,
    async open(options) {
      const owner = lifecycle.signal
      requireActive(owner)
      requireActive(options.signal)
      const scope = createVoiceScope(options.signal)
      const cancel = () => scope.abort(owner.reason)
      const detach = () => {
        owner.removeEventListener('abort', cancel)
        scope.signal.removeEventListener('abort', detach)
        scope.dispose()
      }
      owner.addEventListener('abort', cancel)
      scope.signal.addEventListener('abort', detach)
      try {
        const synthesis = await tts.open({ ...options, signal: scope.signal })
        if (scope.signal.aborted) {
          await synthesis.close()
          requireActive(scope.signal)
        }
        return {
          output: synthesis.output,
          write: (text) => synthesis.write(text),
          flush: () => synthesis.flush(),
          endInput: () => synthesis.endInput().finally(detach),
          close: () => synthesis.close().finally(detach),
        }
      } catch (error) {
        detach()
        throw error
      }
    },
  }
}

export function createScopedContext(
  base: StackchanContext,
  siblings?: LifecycleChildren,
  setTorqueHold?: ReturnType<typeof createTorqueHolds>,
): StackchanContext {
  const children: LifecycleChildren = new Set()
  const { lifecycle, register } = createContextLifecycle(
    () => (children.size ? closeContextChildren(children) : undefined),
    () => siblings?.delete(lifecycle),
  )
  siblings?.add(lifecycle)

  const closed = () => {
    if (lifecycle.closed || base.lifecycle?.closed) {
      return err<ModOperationError>({ code: 'context-closed', message: 'Stack-chan context is closed' })
    }
  }
  const requireOpen = () => {
    if (closed()) throw new Error('Stack-chan context is closed')
  }
  const own = (release: () => void) => {
    const detach = register(() => release())
    return () => {
      detach()
      release()
    }
  }
  const subscribe =
    <Args extends unknown[]>(add: (...args: Args) => () => void) =>
    (...args: Args) => {
      if (closed()) return () => {}
      let release: (() => void) | undefined = add(...args)
      return own(() => {
        const unsubscribe = release
        release = undefined
        unsubscribe?.()
      })
    }
  const subscribeInput = <Event>(add: (listener: (event: Event) => void) => () => void) => {
    const subscribeScoped = subscribe(add)
    return (listener: (event: Event) => void) =>
      subscribeScoped((event) => {
        if (!closed()) listener(event)
      })
  }
  const disposable = (handle: Disposable | undefined) => {
    const release = handle?.[Symbol.dispose]
    if (!handle || typeof release !== 'function') return inactiveDisposable
    handle[Symbol.dispose] = own(() => release.call(handle))
    return handle
  }
  const ownClose = <Handle extends CloseHandle>(handle: Handle, done?: Promise<unknown>) => {
    const close = handle.close.bind(handle) as Handle['close']
    let closing: Promise<CloseOutcome> | undefined
    let released = false
    let completed: ReturnType<CloseHandle['close']> | Promise<CloseOutcome>
    const detach = register(() => {
      if (released) return
      const outcome = handle.close()
      if (outcome instanceof Promise) return outcome.then(checkCleanup)
      checkCleanup(outcome)
    })
    void done?.then(detach, detach)
    const complete = (result: CloseOutcome) => {
      if (!result || result.ok) {
        released = true
        detach()
      }
      return result
    }
    handle.close = ((...args: Parameters<Handle['close']>) => {
      if (closing) return closing
      if (released) return completed
      const result = close(...args)
      if (result instanceof Promise) {
        closing = result.then(complete).finally(() => {
          closing = undefined
        })
        completed = closing
        return completed
      }
      completed = complete(result)
      return completed
    }) as Handle['close']
    return handle
  }
  const open = async <Handle extends CloseHandle & { done?: Promise<unknown> }>(
    acquire: () => AsyncResult<Handle, ModOperationError>,
    waitOnClose = false,
  ): AsyncResult<Handle, ModOperationError> => {
    const unavailable = closed()
    if (unavailable) return unavailable
    const pending = acquire()
    const detach = waitOnClose
      ? register(async () => {
          const result = await pending
          if (result.ok === true) checkCleanup(await result.value.close())
        })
      : undefined
    const result = await pending.catch((cause: unknown) => {
      const unavailableAfterRejection = closed()
      if (unavailableAfterRejection) return unavailableAfterRejection
      detach?.()
      throw cause
    })
    const unavailableAfterOpen = closed()
    if (unavailableAfterOpen) {
      if (!waitOnClose && result.ok === true) {
        try {
          checkCleanup(await result.value.close())
        } catch (error) {
          if (typeof trace === 'function') trace(`[lifecycle] late cleanup failed: ${String(error)}\n`)
        }
      }
      return unavailableAfterOpen
    }
    detach?.()
    if (result.ok === true) ownClose(result.value, result.value.done)
    return result
  }
  const prepareConversation = <Options>(
    prepare: (options: Options) => Result<PreparedConversation, ModOperationError>,
  ) => ({
    create(options: Options) {
      const created = closed() ?? prepare(options)
      if (created.ok === false) return created
      const prepared: PreparedConversation & {
        start(signal?: LifecycleCapability['signal']): ReturnType<PreparedConversation['start']>
      } = created.value
      return ok({ start: () => open(() => prepared.start(lifecycle.signal)) })
    },
  })

  const ui = base.ui
  const input = base.input
  const audio = base.audio
  const motion = base.motion
  const applyTorqueHold = motion && (setTorqueHold ?? torqueHoldsFor(motion))
  const torqueOwner = {}
  let detachTorque: (() => void) | undefined
  let torqueRevision = 0
  const conversation = base.conversation
  const connectivity = base.connectivity
  const panel = input?.touchPanel
  const imu = input?.imu
  type ImuListener = NonNullable<NonNullable<InputCapability['imu']>['onEvent']>
  let imuHandler: ImuListener | undefined
  const imuListeners = new Set<ImuListener>()
  let releaseImu: (() => void) | undefined
  let imuEnabled = true
  let imuStarted = false
  const updateImu = () => {
    if (!imu || closed() || !imuEnabled || !(imuStarted || imuHandler || imuListeners.size)) {
      releaseImu?.()
      releaseImu = undefined
      return
    }
    const dispatchImu: ImuListener = (event) => {
      if (closed() || !imuEnabled) return
      const listeners = Array.from(imuListeners)
      if (imuHandler) {
        try {
          imuHandler(event)
        } catch (error) {
          trace(`[IMU] listener error ${error instanceof Error ? error.message : String(error)}\n`)
        }
      }
      for (const listener of listeners) {
        if (closed() || !imuEnabled) break
        if (!imuListeners.has(listener)) continue
        try {
          listener(event)
        } catch (error) {
          trace(`[IMU] listener error ${error instanceof Error ? error.message : String(error)}\n`)
        }
      }
    }
    if (!releaseImu) {
      if (typeof imu.subscribe === 'function') {
        releaseImu = imu.subscribe(dispatchImu)
      } else {
        imu.onEvent = dispatchImu
        imu.start?.()
        releaseImu = () => {
          if (imu.onEvent === dispatchImu) imu.onEvent = undefined
          imu.stop?.()
        }
      }
    }
  }
  const stopImu = () => {
    imuEnabled = false
    imuStarted = false
    updateImu()
  }
  const closeImu = () => {
    imuHandler = undefined
    imuListeners.clear()
    stopImu()
  }
  if (imu) register(closeImu)
  let clearTouchHandler: (() => void) | undefined
  let touchHandler: NonNullable<InputCapability['touchPanel']>['onEvent']
  const touchSubscriptions = new Set<() => void>()
  const camera: (StackchanContext['camera'] & Partial<RuntimeCameraCapability>) | undefined = base.camera
  const clearTouchListeners = () => {
    clearTouchHandler?.()
    for (const unsubscribe of touchSubscriptions) unsubscribe()
  }
  const openRealtimePerformance = conversation?.openRealtimePerformance?.bind(conversation)
  const showBalloonLines = ui?.showBalloonLines?.bind(ui)
  const media = audio?.media
  const radio = audio?.webRadio
  const miniApps = ui?.miniApps
  const peer = connectivity?.localPeer
  const remote = conversation?.remoteSession
  const scopedAudio: AudioCapability | undefined = audio && {
    get volume() {
      return audio.volume
    },
    set volume(value) {
      audio.volume = value
    },
    get speaker() {
      return audio.speaker
    },
    get microphone() {
      return audio.microphone
    },
    createCancelScope(parent) {
      const scope = audio.createCancelScope(parent ?? lifecycle.signal)
      const listener = () => scope.abort(lifecycle.signal.reason)
      if (parent && parent !== lifecycle.signal) lifecycle.signal.addEventListener('abort', listener)
      if (closed()) scope.abort(lifecycle.signal.reason)
      return {
        ...scope,
        dispose() {
          lifecycle.signal.removeEventListener('abort', listener)
          scope.dispose()
        },
      }
    },
    pcm: audio.pcm,
    setSpeechPlayback: (...args) => closed() ?? audio.setSpeechPlayback(...args),
    say: async (...args) => closed() ?? audio.say(...args),
    sing: async (...args) => closed() ?? audio.sing(...args),
    record: async (...args) => closed() ?? audio.record(...args),
    tone: async (...args) => closed() ?? audio.tone(...args),
    playAudio: async (...args) => closed() ?? audio.playAudio(...args),
    media: media && {
      open: ((source, options) =>
        open(() =>
          source.mode === 'finite' ? media.open(source, options) : media.open(source, options),
        )) as NonNullable<AudioCapability['media']>['open'],
    },
    webRadio: radio && { open: (options) => open(() => radio.open(options)) },
  }
  const scopedInput: InputCapability | undefined = input && {
    get touch() {
      return input.touch
    },
    imu: imu && {
      get onEvent() {
        return imuHandler
      },
      set onEvent(listener) {
        if (closed()) return
        imuHandler = listener
        if (listener) imuEnabled = true
        updateImu()
      },
      subscribe(listener) {
        if (closed()) return () => {}
        const subscription: ImuListener = (event) => listener(event)
        imuListeners.add(subscription)
        imuEnabled = true
        updateImu()
        return () => {
          imuListeners.delete(subscription)
          updateImu()
        }
      },
      start() {
        if (closed()) return
        imuEnabled = true
        imuStarted = true
        updateImu()
      },
      stop: stopImu,
      close: closeImu,
    },
    button:
      input.button &&
      Object.fromEntries(
        Object.entries(input.button).flatMap(([key, button]) =>
          typeof button?.subscribe === 'function'
            ? [[key, { subscribe: subscribeInput(button.subscribe.bind(button)) }]]
            : [],
        ),
      ),
    touchPanel: panel && {
      get sample() {
        return panel.sample
      },
      get onEvent() {
        return touchHandler
      },
      set onEvent(value) {
        if (closed()) return
        clearTouchHandler?.()
        if (!value) return
        const listener: typeof value = (...args) => {
          if (!closed()) value(...args)
        }
        const unsubscribe = subscribeTouch(panel, listener)
        touchHandler = value
        clearTouchHandler = own(() => {
          unsubscribe()
          clearTouchHandler = undefined
          touchHandler = undefined
        })
      },
      subscribe(listener) {
        if (closed()) return () => {}
        const release = panel.subscribe((event) => {
          if (!closed()) listener(event)
        })
        const unsubscribe = own(() => {
          if (touchSubscriptions.delete(unsubscribe)) release()
        })
        touchSubscriptions.add(unsubscribe)
        return unsubscribe
      },
      configure: (options) => panel.configure(options),
      start: () => panel.start(),
      stop: clearTouchListeners,
      close: clearTouchListeners,
    },
  }
  const localModel = conversation?.LocalModelTTS
  const gemini = conversation?.GeminiSpeechTTS
  const scopedConversation: ConversationCapability | undefined = conversation && {
    LocalModelTTS: localModel && {
      create(options) {
        const result = closed() ?? localModel.create(options)
        return result.ok ? ok(scopeSpeechTTS(result.value, lifecycle)) : result
      },
    },
    GeminiSpeechTTS: gemini && {
      create(options) {
        const result = closed() ?? gemini.create(options)
        return result.ok ? ok(scopeSpeechTTS(result.value, lifecycle)) : result
      },
    },
    PushToTalk: {
      create: () => closed() ?? conversation.PushToTalk.create(),
    },
    CascadedConversation:
      conversation.CascadedConversation &&
      prepareConversation(conversation.CascadedConversation.create.bind(conversation.CascadedConversation)),
    LiveConversation:
      conversation.LiveConversation &&
      prepareConversation(conversation.LiveConversation.create.bind(conversation.LiveConversation)),
    remoteSession: remote && {
      get state() {
        return remote.state
      },
      get lastError() {
        return remote.lastError
      },
      get transportState() {
        return remote.transportState
      },
      get activationState() {
        return remote.activationState
      },
      activate: () => closed() ?? remote.activate(),
      deactivate: () => remote.deactivate(),
      requestStart: () => closed() ?? remote.requestStart(),
      requestStop: () => remote.requestStop(),
      subscribe: subscribe(remote.subscribe.bind(remote)),
      subscribeTransport: subscribe(remote.subscribeTransport.bind(remote)),
    },
    openRealtimePerformance:
      openRealtimePerformance &&
      (() => {
        requireOpen()
        return ownClose(openRealtimePerformance())
      }),
  }

  const scoped: StackchanContext = {
    get face() {
      return base.face
    },
    motion: motion &&
      applyTorqueHold && {
        ...motion,
        get pose() {
          return motion.pose
        },
        refreshPose:
          motion.refreshPose &&
          (() => {
            if (!closed()) motion.refreshPose?.()
          }),
        setPose: async (...args) => closed() ?? motion.setPose(...args),
        async setTorque(torque) {
          if (!torque) {
            if (!detachTorque) return closed() ?? ok(undefined)
            const release = detachTorque
            const revision = torqueRevision
            const result = await applyTorqueHold(torqueOwner, false)
            if (result.ok === true && detachTorque === release && torqueRevision === revision) {
              release()
              detachTorque = undefined
            }
            return result
          }
          const unavailable = closed()
          if (unavailable) return unavailable
          torqueRevision++
          detachTorque ??= register(async () => {
            detachTorque = undefined
            checkCleanup(await applyTorqueHold(torqueOwner, false, false, true))
          })
          return applyTorqueHold(torqueOwner, true)
        },
        acquireTorque: () => open(() => motion.acquireTorque(), true),
        async withTemporaryTorque(move) {
          const acquired = await open(() => motion.acquireTorque(), true)
          if (acquired.ok === false) return acquired
          const lease = acquired.value
          let result: Awaited<ReturnType<typeof move>>
          let released: Awaited<ReturnType<typeof lease.close>>
          try {
            result = closed() ?? (await move(async (...args) => closed() ?? lease.setPose(...args)))
            if (result?.ok !== true && result?.ok !== false) {
              result = err({ code: 'motion-failed', message: 'Temporary motion callback must return a Result' })
            }
          } catch (cause) {
            result = err({ code: 'motion-failed', message: cause instanceof Error ? cause.message : String(cause) })
          } finally {
            released = await lease.close()
          }
          return result.ok === false ? result : released
        },
        lookAt(position) {
          if (!closed()) motion.lookAt(position)
        },
        lookAway() {
          if (!closed()) motion.lookAway()
        },
      },
    get i18n() {
      return base.i18n
    },
    get lighting() {
      return base.lighting
    },
    get log() {
      return base.log ?? contextLog
    },
    lifecycle,
    input: scopedInput as InputCapability,
    audio: scopedAudio as AudioCapability,
    conversation: scopedConversation as ConversationCapability,
    connectivity: connectivity && {
      network: connectivity.network,
      localPeer: peer && {
        get id() {
          return peer.id
        },
        open: (options) =>
          open(async () => {
            const result = await peer.open(options)
            if (result.ok) {
              const session = result.value
              const add = subscribe(session.subscribe.bind(session))
              const subscriptions = new Set<() => void>()
              const close = session.close.bind(session)
              session.subscribe = (...args) => {
                const release = add(...args)
                const unsubscribe = () => {
                  subscriptions.delete(unsubscribe)
                  release()
                }
                subscriptions.add(unsubscribe)
                return unsubscribe
              }
              session.close = () => {
                try {
                  for (const unsubscribe of subscriptions) unsubscribe()
                } finally {
                  close()
                }
              }
            }
            return result
          }),
      },
      HttpServer: connectivity.HttpServer && {
        create(options) {
          const created = closed() ?? connectivity.HttpServer.create(options)
          if (created.ok === false) return created
          return ok({
            start() {
              const started = closed() ?? created.value.start()
              if (started.ok) ownClose(started.value)
              return started
            },
          })
        },
      },
    },
    camera:
      typeof camera?.open === 'function'
        ? {
            open: (options) => {
              const openScoped = camera.openScoped
              return openScoped
                ? open(() => openScoped(options, lifecycle.signal), true)
                : open(() => camera.open(options))
            },
          }
        : undefined,
    scene: base.scene && {
      create(source) {
        if (closed()) return err({ code: 'closed' })
        const created = base.scene.create(source)
        if (created.ok === false) return created
        const scene: Scene & {
          start(onFinished?: () => void): ReturnType<Scene['start']>
          seekTo(position: number, onFinished?: () => void): ReturnType<Scene['seekTo']>
        } = created.value
        let detach: (() => void) | undefined
        let revision = 0
        let stopping: { owner: typeof detach; result: ReturnType<typeof scene.stop> } | undefined
        function stop() {
          if (stopping && stopping.owner === detach) return stopping.result
          const owner = detach
          const result = scene
            .stop()
            .then((outcome) => {
              if (outcome.ok) {
                owner?.()
                if (detach === owner) detach = undefined
              }
              return outcome
            })
            .finally(() => {
              if (stopping?.result === result) stopping = undefined
            })
          stopping = { owner, result }
          return result
        }
        function trackScene() {
          detach?.()
          detach = register(async () => checkCleanup(await stop()))
        }
        const run = async (operation: () => ReturnType<typeof scene.start>) => {
          if (closed()) return err({ code: 'closed' } as const)
          if (!detach || stopping?.owner === detach) trackScene()
          const owner = ++revision
          const detachIfInactive = () => {
            if (revision === owner && (scene.status === 'idle' || scene.status === 'failed')) {
              detach?.()
              detach = undefined
            }
          }
          try {
            const result = await operation()
            if (result.ok === false) detachIfInactive()
            return result
          } catch (cause) {
            detachIfInactive()
            throw cause
          }
        }
        const detachOnFinish = () => {
          const owner = revision
          return () => {
            if (revision === owner) {
              detach?.()
              detach = undefined
            }
          }
        }
        return ok({
          get status() {
            return scene.status
          },
          get positionMs() {
            return scene.positionMs
          },
          get lastError() {
            return scene.lastError
          },
          start: () => run(() => scene.start(detachOnFinish())),
          play: () =>
            run(async () => {
              const finished = detachOnFinish()
              const result = await scene.play()
              if (result.ok === true && scene.status === 'finished') finished()
              return result
            }),
          seekTo: (position) => run(() => scene.seekTo(position, detachOnFinish())),
          pause: () => scene.pause(),
          stop,
        })
      },
    },
    ui: ui && {
      ...ui,
      get controller() {
        return ui.controller
      },
      get application() {
        return ui.application
      },
      get faceMotionEnabled() {
        return ui.faceMotionEnabled
      },
      miniApps: miniApps && {
        register: subscribe((definition, createContext) =>
          miniApps.register(definition, createContext === null ? null : createChild),
        ),
      },
      pauseFaceMotion: ui.pauseFaceMotion && subscribe(ui.pauseFaceMotion.bind(ui)),
      showFace() {
        if (!closed()) ui.showFace()
      },
      setMain(content, options) {
        if (closed()) return () => {}
        const onClose = typeof options === 'function' ? options : options?.onClose
        let detach: (() => void) | undefined
        let exited = false
        const close = ui.setMain(content, {
          onClose() {
            exited = true
            detach?.()
            onClose?.()
          },
        })
        if (!exited) detach = register(close)
        return () => {
          detach?.()
          close()
        }
      },
      drawer: ui.drawer && {
        ...ui.drawer,
        addDrawerButton(button) {
          if (closed()) return inactiveDisposable
          return disposable(ui.drawer.addDrawerButton(button))
        },
      },
      showBalloon(text, options) {
        if (closed()) return inactiveDisposable
        return disposable(ui.showBalloon(text, options))
      },
      showBalloonLines:
        showBalloonLines &&
        ((lines, options) => {
          if (closed()) return inactiveDisposable
          return disposable(showBalloonLines(lines, options))
        }),
    },
  }
  function createChild() {
    requireOpen()
    return createScopedContext(base, children, applyTorqueHold)
  }
  return Object.assign(scoped, { createScopedContext: createChild })
}

export const contextLog: StackchanContext['log'] = {
  info: (message) => writeLog('', message),
  warn: (message) => writeLog('[warn] ', message),
  error: (message) => writeLog('[error] ', message),
  debug: (message) => writeLog('[debug] ', message),
}

function writeLog(prefix: string, message: string) {
  if (typeof trace === 'function') trace(prefix + message + (message.endsWith('\n') ? '' : '\n'))
}
