import type {
  AudioCapability,
  ConversationCapability,
  InputCapability,
  LifecycleCapability,
  ModOperationError,
  PreparedConversation,
  StackchanContext,
} from './capabilities.js'
import type { CloseHandler } from 'owned-resources'
import { createVoiceScope, deferred } from 'stackchan/voice/scope'
import { type AsyncResult, err, ok, type Result } from 'stackchan-result'

type LifecycleStateEntry = {
  rollback(): boolean
  failure?: { cause: unknown }
}

let lifecycleState: WeakMap<LifecycleCapability, LifecycleStateEntry> | undefined

function getLifecycleState(): WeakMap<LifecycleCapability, LifecycleStateEntry> {
  return (lifecycleState ??= new WeakMap())
}

export function rollbackContext(lifecycle: LifecycleCapability): boolean {
  return lifecycleState?.get(lifecycle)?.rollback() ?? false
}

export function lifecycleFailure(lifecycle: LifecycleCapability, fallbackMessage: string): unknown {
  const failure = lifecycleState?.get(lifecycle)?.failure
  return failure ? failure.cause : new Error(fallbackMessage)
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
        const pending = handlers.pop()!()
        if (pending && typeof pending.then === 'function') await pending
      } catch (cause) {
        state.failure ??= { cause }
      }
    }
    drained = true
    cancellation.dispose()
    afterDrain?.()
    if (!state.failure) return ok(undefined)
    const { cause } = state.failure
    try {
      return err({ code: 'lifecycle-failed', message: cause instanceof Error ? cause.message : String(cause) })
    } catch {
      return err({ code: 'lifecycle-failed', message: 'Stack-chan context cleanup failed' })
    }
  }

  function startClose(): ReturnType<LifecycleCapability['close']> {
    if (closing) return closing
    const completion = deferred<Result<void, ModOperationError>>()
    closing = completion.promise
    cancellation.abort()
    void drain().then(completion.resolve)
    return completion.promise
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

type CloseResult = void | Result<unknown, { code: string }>
type LifecycleChildren = Set<LifecycleCapability>
const inactiveDisposable: Disposable = Object.freeze({ [Symbol.dispose]() {} })

function checkCleanup(result: CloseResult) {
  if (result && result.ok === false) {
    const { error } = result
    throw new Error('message' in error ? String(error.message) : error.code)
  }
}

export async function closeContextChildren(children: LifecycleChildren): Promise<void> {
  const results = await Promise.all([...children].reverse().map((child) => child.close()))
  for (const result of results) checkCleanup(result)
}

export function createScopedContext(base: StackchanContext, siblings?: LifecycleChildren): StackchanContext {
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
  const disposable = (handle: Disposable | undefined) => {
    if (!handle) return inactiveDisposable
    const release = handle[Symbol.dispose].bind(handle)
    handle[Symbol.dispose] = own(release)
    return handle
  }
  const ownClose = <Handle extends { close: (...args: never[]) => CloseResult | Promise<CloseResult> }>(
    handle: Handle,
    done?: Promise<unknown>,
  ) => {
    const close = handle.close.bind(handle) as Handle['close']
    let closing: Promise<CloseResult> | undefined
    let released = false
    let completed: CloseResult | Promise<CloseResult> = undefined
    const detach = register(() => {
      if (released) return
      const outcome = handle.close()
      if (outcome instanceof Promise) return outcome.then(checkCleanup)
      checkCleanup(outcome)
    })
    void done?.then(detach, detach)
    const complete = (result: CloseResult) => {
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
        return (completed = closing)
      }
      return (completed = complete(result))
    }) as Handle['close']
    return handle
  }
  const open = async <Handle extends { close: () => CloseResult | Promise<CloseResult>; done?: Promise<unknown> }>(
    acquire: () => AsyncResult<Handle, ModOperationError>,
  ): AsyncResult<Handle, ModOperationError> => {
    const unavailable = closed()
    if (unavailable) return unavailable
    const pending = acquire()
    const detach = register(async () => {
      const result = await pending
      if (result.ok) checkCleanup(await result.value.close())
    })
    const result = await pending
    if (closed()) return closed()!
    detach()
    if (result.ok) ownClose(result.value, result.value.done)
    return result
  }
  const prepareConversation = <Options>(
    prepare: (options: Options) => Result<PreparedConversation, ModOperationError>,
  ) => ({
    create(options: Options) {
      const created = closed() ?? prepare(options)
      if (!created.ok) return created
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
  const conversation = base.conversation
  const connectivity = base.connectivity
  const panel = input?.touchPanel
  let detachTouchHandler: (() => void) | undefined
  const media = audio?.media
  const radio = audio?.webRadio
  const miniApps = ui?.miniApps
  const peer = connectivity?.localPeer
  const findHub = connectivity?.findHub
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
    get imu() {
      return input.imu
    },
    button:
      input.button &&
      Object.fromEntries(
        Object.entries(input.button).map(([key, button]) => [
          key,
          { subscribe: subscribe(button.subscribe.bind(button)) },
        ]),
      ),
    touchPanel: panel && {
      get sample() {
        return panel.sample
      },
      get onEvent() {
        return panel.onEvent
      },
      set onEvent(value) {
        if (closed()) return
        panel.onEvent = value
        detachTouchHandler?.()
        detachTouchHandler =
          value &&
          register(() => {
            if (panel.onEvent === value) panel.onEvent = undefined
            detachTouchHandler = undefined
          })
      },
      subscribe: (listener) => subscribe(panel.subscribe.bind(panel))(listener),
      configure: (options) => panel.configure(options),
      start: () => panel.start(),
      stop: () => panel.stop(),
      close: () => panel.close(),
    },
  }
  const scopedConversation: ConversationCapability | undefined = conversation && {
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
      conversation.openRealtimePerformance &&
      (() => {
        requireOpen()
        return ownClose(conversation.openRealtimePerformance!())
      }),
  }

  const scoped: StackchanContext = {
    get face() {
      return base.face
    },
    motion: motion && {
      ...motion,
      get pose() {
        return motion.pose
      },
      acquireTorque: () => open(() => motion.acquireTorque()),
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
    input: scopedInput!,
    audio: scopedAudio!,
    conversation: scopedConversation!,
    connectivity: connectivity && {
      network: connectivity.network,
      ...(findHub && {
        findHub: {
          get deviceId() {
            return findHub.deviceId
          },
          open: (options) =>
            open(async () => {
              const result = await findHub.open(options)
              if (!result.ok) return result
              const session = result.value
              const subscriptions = new Set<() => void>()
              const add = subscribe(session.subscribe.bind(session))
              let released = false
              const scoped = {
                deviceId: session.deviceId,
                getSnapshot: () => session.getSnapshot(),
                subscribe(listener: Parameters<typeof session.subscribe>[0]) {
                  if (released || closed()) return () => {}
                  const unsubscribe = add(listener)
                  const release = () => {
                    subscriptions.delete(release)
                    unsubscribe()
                  }
                  subscriptions.add(release)
                  return release
                },
                enableRadio: () => closed() ?? session.enableRadio(),
                disableRadio: () => closed() ?? session.disableRadio(),
                allowIdentify: () => closed() ?? session.allowIdentify(),
                allowKeyRecovery: () => closed() ?? session.allowKeyRecovery(),
                eraseOwner: () => closed() ?? session.eraseOwner(),
                stopSound: () => closed() ?? session.stopSound(),
                close() {
                  released = true
                  for (const release of subscriptions) release()
                  return session.close()
                },
                [Symbol.dispose]() {
                  checkCleanup(this.close())
                },
              }
              return ok(scoped)
            }),
        },
      }),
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
          if (!created.ok) return created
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
    camera: base.camera && { open: (options) => open(() => base.camera!.open(options)) },
    scene: base.scene && {
      create(source) {
        if (closed()) return err({ code: 'closed' })
        const created = base.scene.create(source)
        if (!created.ok) return created
        const scene = created.value
        let detach: (() => void) | undefined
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
        trackScene()
        const run = (operation: () => ReturnType<typeof scene.start>) => {
          if (closed()) return Promise.resolve(err({ code: 'closed' } as const))
          if (!detach || stopping?.owner === detach) trackScene()
          return operation()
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
          start: () => run(() => scene.start()),
          play: () => run(() => scene.play()),
          seekTo: (position) => run(() => scene.seekTo(position)),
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
      pauseFaceMotion: ui.pauseFaceMotion && subscribe(() => ui.pauseFaceMotion!()),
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
        ui.showBalloonLines &&
        ((lines, options) => {
          if (closed()) return inactiveDisposable
          return disposable(ui.showBalloonLines!(lines, options))
        }),
    },
  }
  function createChild() {
    requireOpen()
    return createScopedContext(base, children)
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
