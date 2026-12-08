import assert from 'node:assert/strict'
import { registerHooks } from 'node:module'
import { test } from 'node:test'
import type { ConversationEvent, VoiceSignal } from '../../modules/voice/contracts.js'

const host = new URL('../../../../host/', import.meta.url)
const aliases: Record<string, string> = {
  'avatar-expression': 'modules/ui/state/avatar-expression.ts',
  'domain-values': 'modules/util/domain-values.ts',
  'effects/speech-balloon': 'app/__tests__/fakes/speech-balloon.ts',
  'face-state': 'modules/ui/state/face-state.ts',
  'gaze-tracking-state': 'modules/motion/internal/gaze-tracking-state.ts',
  'input-event': 'modules/input/input-event.ts',
  'local-peer-types': 'modules/connectivity/local-peer-types.ts',
  localization: 'modules/testing/fakes/localization.ts',
  'mac-address': 'modules/util/sim/mac-address.ts',
  modules: 'modules/testing/fakes/modules.ts',
  'motion-controller': 'modules/motion/motion-controller.ts',
  'owned-resources': 'app/owned-resources.ts',
  'realtime-qos': 'app/realtime-qos.ts',
  'runtime-audio': 'app/runtime-audio.ts',
  'runtime-camera': 'app/runtime-camera.ts',
  'runtime-input': 'app/runtime-input.ts',
  'runtime-lighting': 'app/runtime-lighting.ts',
  'runtime-ui': 'app/runtime-ui.ts',
  'screen-coordinator': 'modules/ui/application/screen-coordinator.ts',
  'stackchan-result': 'modules/util/result.ts',
  'stackchan-util': 'modules/util/stackchan-util.ts',
  'stackchan/voice/audio-arbiter': 'modules/voice/audio-arbiter.ts',
  'stackchan/voice/pipeline': 'modules/voice/pipeline.ts',
  'stackchan/voice/media': 'modules/voice/media.ts',
  'stackchan/voice/scope': 'modules/voice/scope.ts',
  time: 'modules/testing/fakes/time.ts',
  timer: 'modules/testing/fakes/timer.ts',
  'volume-model': 'modules/preferences/volume-model.ts',
}

const hooks = registerHooks({
  resolve(specifier, context, next) {
    return Object.hasOwn(aliases, specifier)
      ? { url: new URL(aliases[specifier], host).href, shortCircuit: true }
      : next(specifier, context)
  },
})
const { default: timer } = await import(new URL(aliases.timer, host).href)
const { resetModules } = await import(new URL(aliases.modules, host).href)
const { StackchanRuntimeContext } = await import(new URL('app/runtime-context.ts', host).href)
const { openModConversation } = await import(new URL('app/mod-conversation.ts', host).href)
hooks.deregister()

function createContext({ runtime = {}, closeHandlers = [], params = {} } = {}) {
  return new StackchanRuntimeContext({
    driver: {},
    closeHandlers,
    ui: { isFaceForeground: false, showFace() {} },
    microphone: { stop() {} },
    speechPlayback: {},
    createVoiceRuntime: () => ({ microphone: { runtime }, speaker: { runtime } }),
    ...params,
  })
}

function expectError(result: { ok: boolean; error?: { code: string } }, code: string) {
  assert.ok(!result.ok && result.error.code === code, `expected ${code}`)
}

function captureConversation<Provider>(resolveProvider: (provider: Provider) => unknown = (provider) => provider) {
  const factory = { create: resolveProvider }
  resetModules({
    'stackchan/voice': { CascadedConversation: factory, getLiveConversation: () => factory },
    'mod-conversation': {
      async openModConversation({ conversation: provider, ...session }) {
        return { ok: true, value: { provider, ...session } }
      },
    },
  })
}

for (const name of ['CascadedConversation', 'LiveConversation']) {
  test(`${name}.create snapshots options and preserves adapter identities and accessors`, async () => {
    captureConversation()
    const stt = {}
    const signaling = {}
    let getterCalls = 0
    const provider = {
      voice: 'original',
      stt,
      signaling,
      get currentVoice() {
        return this.voice
      },
      set currentVoice(value: string) {
        this.voice = value
      },
      get agent() {
        getterCalls++
        throw new Error('provider getter accessed')
      },
    }
    const mediaBudget = { maxBufferedBytes: 4096, maxBufferedMs: 100 }
    const prepared = createContext().conversation[name].create({ provider, mediaBudget })
    assert.ok(prepared.ok && getterCalls === 0, 'create must defer provider getters')
    provider.voice = 'changed'
    provider.stt = {}
    provider.signaling = {}
    mediaBudget.maxBufferedBytes = 8192
    mediaBudget.maxBufferedMs = 200

    const started = await prepared.value.start()
    assert.ok(started.ok, 'conversation must start')
    const captured = started.value
    assert.ok(captured.provider.voice === 'original', 'start must use the original voice')
    assert.ok(
      captured.provider.stt === stt && captured.provider.signaling === signaling,
      'adapter identities must survive',
    )
    assert.ok(
      captured.mediaBudget.maxBufferedBytes === 4096 && captured.mediaBudget.maxBufferedMs === 100,
      'start must use the original media budget',
    )
    assert.ok(
      getterCalls === 0 && Object.getOwnPropertyDescriptor(captured.provider, 'agent')?.get,
      'provider getters must be preserved without evaluation',
    )
    assert.equal(captured.provider.currentVoice, 'changed')
    captured.provider.currentVoice = 'updated through setter'
    assert.equal(provider.voice, 'updated through setter')
  })
}

test('CascadedConversation.create preserves callable STT adapters', async () => {
  captureConversation()
  const stt = Object.assign(() => {}, { open() {} })
  const prepared = createContext().conversation.CascadedConversation.create({ provider: { stt } })
  assert.ok(prepared.ok)

  const started = await prepared.value.start()
  assert.ok(started.ok)
  assert.equal(started.value.provider.stt, stt)
  assert.equal(started.value.provider.stt.open, stt.open)
})

test('LiveConversation.create snapshots callable providers', async () => {
  captureConversation()
  const provider = Object.assign(() => {}, { apiKey: 'test', voice: 'before' })
  const prepared = createContext().conversation.LiveConversation.create({ provider })
  assert.ok(prepared.ok)
  provider.voice = 'after'

  const started = await prepared.value.start()
  assert.ok(started.ok)
  assert.equal(started.value.provider.voice, 'before')
  for (const key of ['call', 'apply', 'bind']) {
    assert.equal(started.value.provider[key], undefined)
  }
})

test('LiveConversation.create isolates the prepared provider from later Object.prototype additions', async () => {
  captureConversation()
  const prepared = createContext().conversation.LiveConversation.create({ provider: {} })
  assert.ok(prepared.ok)
  const key = Symbol('late provider property')
  try {
    Object.defineProperty(Object.prototype, key, { value: 'late addition', configurable: true })
    const started = await prepared.value.start()
    assert.ok(started.ok)
    assert.equal(started.value.provider[key], undefined)
  } finally {
    Reflect.deleteProperty(Object.prototype, key)
  }
})

test('CascadedConversation.create preserves unrelated provider triggers', async () => {
  captureConversation()
  const triggers = ['wake']
  const prepared = createContext().conversation.CascadedConversation.create({ provider: { triggers } })
  assert.ok(prepared.ok)

  const started = await prepared.value.start()
  assert.ok(started.ok)
  assert.equal(started.value.provider.triggers, triggers)
})

test('LiveConversation.create snapshots delegation and trigger settings', async () => {
  captureConversation()
  const tools = {}
  const provider = {
    apiKey: 'test',
    delegation: { kind: 'hosted', model: 'original model', instructions: 'original instructions', tools },
    triggers: [
      {
        type: 'decisions',
        event_type: 'session.input_transcript.delta',
        decisions: {
          questions: [
            {
              type: 'choice',
              name: 'action',
              instructions: 'Choose an action',
              choices: [{ value: 'original choice' }],
            },
          ],
        },
      },
    ],
  }
  const prepared = createContext().conversation.LiveConversation.create({ provider })
  assert.ok(prepared.ok)
  provider.delegation.model = 'changed model'
  provider.triggers[0].decisions.questions[0].choices[0].value = 'changed choice'

  const started = await prepared.value.start()
  assert.ok(started.ok)
  const captured = started.value.provider
  assert.equal(captured.delegation.model, 'original model')
  assert.equal(captured.delegation.tools, tools)
  assert.equal(captured.triggers[0].decisions.questions[0].choices[0].value, 'original choice')
})

test('LiveConversation.create snapshots class provider delegation and preserves private getters', async () => {
  class Provider {
    #voice = 'original voice'
    delegation = { kind: 'hosted', model: 'original model' }

    get voice() {
      return this.#voice
    }
  }
  const provider = new Provider()
  captureConversation()
  const prepared = createContext().conversation.LiveConversation.create({ provider })
  assert.ok(prepared.ok)
  provider.delegation.model = 'changed model'

  const started = await prepared.value.start()
  assert.ok(started.ok, started.error?.message)
  const captured = started.value
  assert.equal(captured.provider.delegation.model, 'original model')
  assert.equal(captured.provider.voice, 'original voice')
})

test('LiveConversation.create snapshots inherited provider data properties', async () => {
  const proto = { voice: 'original', delegation: { kind: 'hosted', model: 'original' } }
  captureConversation()
  const prepared = createContext().conversation.LiveConversation.create({ provider: Object.create(proto) })
  assert.ok(prepared.ok)
  proto.voice = 'changed'
  proto.delegation.model = 'changed'

  const started = await prepared.value.start()
  assert.ok(started.ok, started.error?.message)
  assert.equal(started.value.provider.voice, 'original')
  assert.equal(started.value.provider.delegation.model, 'original')
})

test('LiveConversation.create ignores delegation added to the provider prototype after create', async () => {
  const proto: { delegation?: { kind: string; model: string } } = {}
  captureConversation()
  const prepared = createContext().conversation.LiveConversation.create({ provider: Object.create(proto) })
  assert.ok(prepared.ok)
  proto.delegation = { kind: 'hosted', model: 'late' }

  const started = await prepared.value.start()
  assert.ok(started.ok, started.error?.message)
  assert.equal(started.value.provider.delegation, undefined)
})

test('LiveConversation.create preserves the receiver of an own provider callback', async () => {
  class Provider {
    #count = 0
    onTranscript = function (this: Provider) {
      return ++this.#count
    }
  }
  captureConversation()
  const prepared = createContext().conversation.LiveConversation.create({ provider: new Provider() })
  assert.ok(prepared.ok)

  const started = await prepared.value.start()
  assert.ok(started.ok, started.error?.message)
  assert.equal(started.value.provider.onTranscript(), 1)
  assert.equal(started.value.provider.onTranscript(), 2)
})

test('LiveConversation.create exposes non-enumerable own Live options when spread', async () => {
  class Provider {
    get internalPrototype() {
      return 'prototype'
    }
  }
  const onToolResult = () => 'callback result'
  const provider = Object.defineProperties(new Provider(), {
    instructions: { get: () => 'original instructions' },
    onToolResult: { value: onToolResult },
    internalOwn: { value: 'own' },
  })
  captureConversation((options: object) => ({ ...options }))
  const prepared = createContext().conversation.LiveConversation.create({ provider })
  assert.ok(prepared.ok)

  const started = await prepared.value.start()
  assert.ok(started.ok)
  const settings = started.value.provider
  assert.equal(settings.instructions, 'original instructions')
  assert.equal(settings.onToolResult(), 'callback result')
  assert.equal(Object.hasOwn(settings, 'internalOwn'), false)
  assert.equal(Object.hasOwn(settings, 'internalPrototype'), false)
})

test('LiveConversation.create snapshots the client delegation kind from a prototype getter', async () => {
  const delegate = {
    async run() {
      return []
    },
  }
  class ClientDelegation {
    delegate = delegate

    get kind() {
      return 'client' as const
    }
  }
  captureConversation()
  const provider = { delegation: new ClientDelegation() }
  const prepared = createContext().conversation.LiveConversation.create({ provider })
  assert.ok(prepared.ok)

  const started = await prepared.value.start()
  assert.ok(started.ok, started.error?.message)
  const captured = started.value.provider.delegation
  assert.deepEqual(captured, { kind: 'client', delegate })
  assert.equal(captured.delegate, delegate)
})

test('LiveConversation.create snapshots media budget limits from prototype getters', async () => {
  captureConversation()
  class MediaBudget {
    milliseconds = 100
    bytes = 4096
    get maxBufferedMs() {
      return this.milliseconds
    }
    get maxBufferedBytes() {
      return this.bytes
    }
  }
  const mediaBudget = new MediaBudget()
  const prepared = createContext().conversation.LiveConversation.create({ provider: {}, mediaBudget })
  assert.ok(prepared.ok)
  mediaBudget.milliseconds = 200
  mediaBudget.bytes = 8192

  const started = await prepared.value.start()
  assert.ok(started.ok)
  assert.deepEqual(started.value.mediaBudget, { maxBufferedMs: 100, maxBufferedBytes: 4096 })
})

test('LiveConversation.create returns an error when a media budget getter throws an unstringifiable value', () => {
  const { LiveConversation } = createContext().conversation
  const result = LiveConversation.create({
    provider: {},
    get mediaBudget() {
      throw Object.create(null)
    },
  })
  expectError(result, 'conversation-failed')
})

test('LiveConversation.create returns errors for invalid options and checks closure first', async () => {
  const context = createContext()
  const { LiveConversation } = context.conversation
  const unreadable = {
    get mediaBudget() {
      throw new Error('media budget unavailable')
    },
  }
  expectError(LiveConversation.create(undefined), 'conversation-failed')
  expectError(LiveConversation.create(null), 'conversation-failed')
  expectError(LiveConversation.create(unreadable), 'conversation-failed')
  expectError(LiveConversation.create({ provider: {}, mediaBudget: 100 }), 'conversation-failed')
  expectError(
    LiveConversation.create({
      provider: {},
      mediaBudget: {
        get maxBufferedMs() {
          throw new Error('media budget limit unavailable')
        },
      },
    }),
    'conversation-failed',
  )

  const closed = await context.lifecycle.close()
  assert.equal(closed.ok, true, closed.error?.message)
  expectError(LiveConversation.create(undefined), 'context-closed')
  expectError(LiveConversation.create(unreadable), 'context-closed')
})

for (const [method, path] of [
  ['constructor', '/'],
  ['GET', { startsWith: () => true }],
]) {
  test(`HttpServer.create rejects ${method} ${path} before constructing a server`, () => {
    let constructed = 0
    resetModules({
      'http-server-service': {
        HttpServerService: class {
          constructor() {
            constructed++
          }
        },
      },
    })
    const created = createContext().connectivity.HttpServer.create({ routes: [{ method, path, handle() {} }] })
    expectError(created, 'http-invalid-options')
    assert.equal(constructed, 0)
  })
}

test('context close aborts a conversation startup awaited by MOD cleanup', { timeout: 1000 }, async () => {
  const entered = Promise.withResolvers<void>()
  let aborted = false
  const conversation = {
    open({ signal }) {
      return new Promise((_, reject) => {
        signal.addEventListener('abort', () => {
          aborted = true
          reject(signal.reason)
        })
        entered.resolve()
      })
    },
  }
  resetModules({
    'stackchan/voice': { CascadedConversation: { create: () => conversation } },
    'mod-conversation': { openModConversation },
  })
  let startup: Promise<{ ok: boolean; error?: { code: string } }>
  let cleaned = false
  const context = createContext({
    runtime: {
      async acquire() {
        return { close() {} }
      },
    },
    closeHandlers: [
      async () => {
        expectError(await startup, 'context-closed')
        cleaned = true
      },
    ],
  })
  const prepared = context.conversation.CascadedConversation.create({ provider: {} })
  assert.ok(prepared.ok)
  startup = prepared.value.start()
  await entered.promise
  assert.equal((await context.lifecycle.close()).ok, true)
  assert.equal(aborted, true)
  assert.equal(cleaned, true)
})

test('context close reports a failed automatic conversation close', async () => {
  const closing = Promise.withResolvers<void>()
  let emit: ((event: ConversationEvent) => void) | undefined
  let released = false
  let closeCalls = 0
  resetModules({
    'stackchan/voice': {
      CascadedConversation: {
        create: () => ({
          async open({ onEvent }) {
            emit = onEvent
            return {
              async setInputEnabled() {},
              close() {
                closeCalls++
                return closing.promise
              },
            }
          },
        }),
      },
    },
    'mod-conversation': { openModConversation },
  })
  const context = createContext({
    runtime: {
      async acquire() {
        return {
          async setInputEnabled() {},
          close() {
            released = true
          },
        }
      },
    },
  })
  const prepared = context.conversation.CascadedConversation.create({ provider: {} })
  assert.ok(prepared.ok)
  assert.ok((await prepared.value.start()).ok)
  assert.ok(emit)
  emit({ type: 'error', code: 'test-failure', fatal: true })
  await Promise.resolve()
  closing.reject(new Error('provider could not stop'))
  await new Promise<void>((resolve) => setImmediate(resolve))

  const result = await context.lifecycle.close()
  expectError(result, 'lifecycle-failed')
  assert.equal(result.error.message, 'provider could not stop')
  assert.equal(closeCalls, 1)
  assert.equal(released, false)
})

for (const lateCloseFails of [false, true]) {
  test(`context shutdown reflects late conversation cleanup that ${lateCloseFails ? 'fails' : 'succeeds'}`, async () => {
    const stopping = Promise.withResolvers<void>()
    let released = false
    resetModules({
      'stackchan/voice': {
        CascadedConversation: {
          create: () => ({
            async open() {
              return { async setInputEnabled() {}, close: () => stopping.promise }
            },
          }),
        },
      },
      'mod-conversation': { openModConversation },
    })
    const context = createContext({
      runtime: {
        async acquire() {
          return {
            async setInputEnabled() {},
            close() {
              released = true
            },
          }
        },
      },
    })
    const prepared = context.conversation.CascadedConversation.create({ provider: {}, shutdownTimeoutMs: 5 })
    assert.ok(prepared.ok)
    const started = await prepared.value.start()
    assert.ok(started.ok)
    const closing = started.value.close()
    timer.advance(5)
    const timedOut = await closing
    expectError(timedOut, 'conversation-failed')
    assert.match(timedOut.error.message, /conversation cleanup timed out/)
    assert.equal(released, false)

    if (lateCloseFails) stopping.reject(new Error('late adapter close failed'))
    else stopping.resolve()
    await new Promise<void>((resolve) => setImmediate(resolve))
    const result = await context.lifecycle.close()
    assert.equal(released, !lateCloseFails)
    if (lateCloseFails) {
      expectError(result, 'lifecycle-failed')
      assert.equal(result.error.message, 'late adapter close failed')
    } else {
      assert.equal(result.ok, true)
    }
  })
}

for (const lateCloseFails of [false, true]) {
  test(`context shutdown survives stalled startup when late adapter close ${lateCloseFails ? 'fails' : 'succeeds'}`, {
    timeout: 1000,
  }, async () => {
    const entered = Promise.withResolvers<void>()
    const opening = Promise.withResolvers<unknown>()
    const stopping = Promise.withResolvers<void>()
    const calls: string[] = []
    let signal: VoiceSignal | undefined
    resetModules({
      'stackchan/voice': {
        CascadedConversation: {
          create: () => ({
            open(options) {
              signal = options.signal
              entered.resolve()
              return opening.promise
            },
          }),
        },
      },
      'mod-conversation': { openModConversation },
    })
    let startup: Promise<{ ok: boolean; error?: { code: string } }>
    const context = createContext({
      runtime: {
        async acquire() {
          return { close: () => calls.push('lease') }
        },
      },
      params: {
        camera: { stop: () => calls.push('camera') },
        touch: { close: () => calls.push('input') },
        microphone: { stop: () => calls.push('audio') },
        led: { test: { off: () => calls.push('lighting') } },
      },
      closeHandlers: [async () => expectError(await startup, 'context-closed')],
    })
    const prepared = context.conversation.CascadedConversation.create({ provider: {}, shutdownTimeoutMs: 5 })
    assert.ok(prepared.ok)
    startup = prepared.value.start()
    await entered.promise
    const closing = context.lifecycle.close()
    await new Promise<void>((resolve) => setImmediate(resolve))
    assert.equal(signal?.aborted, true)
    assert.deepEqual(calls, [])

    timer.advance(5)
    const result = await closing
    expectError(result, 'lifecycle-failed')
    assert.match(result.error.message, /conversation cleanup timed out/)
    assert.deepEqual(calls, ['camera', 'input', 'audio', 'lighting'])

    opening.resolve({
      close() {
        calls.push('adapter')
        return stopping.promise
      },
    })
    await new Promise<void>((resolve) => setImmediate(resolve))
    assert.equal(calls.at(-1), 'adapter')
    assert.ok(!calls.includes('lease'))
    if (lateCloseFails) stopping.reject(new Error('late adapter close failed'))
    else stopping.resolve()
    await new Promise<void>((resolve) => setImmediate(resolve))
    assert.equal(calls.includes('lease'), !lateCloseFails)
  })
}

for (const name of ['CascadedConversation', 'LiveConversation']) {
  test(`${name}.create reads prototype session options and binds the event handler`, async () => {
    captureConversation()
    class Options {
      #event: unknown
      get provider() {
        return { voice: 'configured' }
      }
      get microphoneMuted() {
        return true
      }
      get event() {
        return this.#event
      }
      onEvent(event: unknown) {
        this.#event = event
      }
    }
    const options = new Options()
    const prepared = createContext().conversation[name].create(options)
    assert.ok(prepared.ok)
    const started = await prepared.value.start()
    assert.ok(started.ok)
    assert.equal(started.value.microphoneMuted, true)
    assert.equal(started.value.provider.voice, 'configured')
    started.value.onEvent('started')
    assert.equal(options.event, 'started')
  })
}

test('LiveConversation provider getters survive the settings spread', async () => {
  const signaling = { createSession() {}, hangup() {} }
  class ApiKeyProvider {
    #apiKey = 'configured'
    get apiKey() {
      return this.#apiKey
    }
    get voice() {
      return 'configured voice'
    }
  }
  class SignalingProvider {
    get signaling() {
      return signaling
    }
  }
  captureConversation((provider: object) => ({ ...provider }))
  const { LiveConversation } = createContext().conversation
  for (const [provider, expected] of [
    [new ApiKeyProvider(), { apiKey: 'configured', voice: 'configured voice' }],
    [new SignalingProvider(), { signaling }],
  ]) {
    const prepared = LiveConversation.create({ provider })
    assert.ok(prepared.ok)
    const started = await prepared.value.start()
    assert.ok(started.ok)
    assert.deepEqual(started.value.provider, expected)
  }
})

test('LiveConversation settings spread includes bound prototype callbacks and skips unrelated getters', async () => {
  class Provider {
    apiKey = 'test'
    #result: unknown
    get unrelated() {
      throw new Error('unrelated getter was evaluated')
    }
    get result() {
      return this.#result
    }
    onToolResult(result: unknown) {
      this.#result = result
    }
  }
  captureConversation((provider: object) => ({ ...provider }))
  const provider = new Provider()
  const prepared = createContext().conversation.LiveConversation.create({ provider })
  assert.ok(prepared.ok)
  const started = await prepared.value.start()
  assert.ok(started.ok)
  started.value.provider.onToolResult('tool output')
  assert.equal(provider.result, 'tool output')
  assert.equal(Object.hasOwn(started.value.provider, 'unrelated'), false)
})

test('prepared history owns messages, content, and image bytes', async () => {
  captureConversation()
  const text = { type: 'input_text', text: 'original' }
  const image = { format: 'jpeg', data: new Uint8Array([1, 2]) }
  const message = { type: 'message', role: 'user', content: [text, { type: 'input_image', image }] }
  const history = [message]
  const prepared = createContext().conversation.CascadedConversation.create({ provider: {}, history })
  assert.ok(prepared.ok)
  text.text = 'changed'
  image.data[0] = 3
  message.content.pop()
  message.role = 'system'
  history.pop()
  const started = await prepared.value.start()
  assert.ok(started.ok)
  assert.deepEqual(started.value.history, [
    {
      type: 'message',
      role: 'user',
      content: [
        { type: 'input_text', text: 'original' },
        { type: 'input_image', image: { format: 'jpeg', data: new Uint8Array([1, 2]) } },
      ],
    },
  ])
})

test('prepared history snapshots nested provider item values', async () => {
  captureConversation()
  const value = { entries: [{ text: 'original' }] }
  const prepared = createContext().conversation.CascadedConversation.create({
    provider: {},
    history: [{ type: 'provider_item', id: 'item', provider: 'test', value }],
  })
  assert.ok(prepared.ok)
  value.entries[0].text = 'changed'
  value.entries.push({ text: 'new' })
  const started = await prepared.value.start()
  assert.ok(started.ok)
  assert.deepEqual(started.value.history, [
    { type: 'provider_item', id: 'item', provider: 'test', value: { entries: [{ text: 'original' }] } },
  ])
})

test('prepared provider history copies buffers and the byte ranges of their views', async () => {
  captureConversation()
  const bytes = new Uint8Array([1, 2, 3, 4, 5, 6])
  const value = {
    buffer: bytes.buffer,
    bytes: bytes.subarray(1, 3),
    words: new Uint16Array(bytes.buffer, 2, 1),
    view: new DataView(bytes.buffer, 3, 2),
  }
  const expectedWord = value.words[0]
  const prepared = createContext().conversation.CascadedConversation.create({
    provider: {},
    history: [{ type: 'provider_item', id: 'item', provider: 'test', value }],
  })
  assert.ok(prepared.ok)
  bytes.fill(0)
  const started = await prepared.value.start()
  assert.ok(started.ok)
  const snapshot = started.value.history[0].value
  assert.deepEqual(new Uint8Array(snapshot.buffer), new Uint8Array([1, 2, 3, 4, 5, 6]))
  assert.deepEqual(snapshot.bytes, new Uint8Array([2, 3]))
  assert.deepEqual(snapshot.words, new Uint16Array([expectedWord]))
  assert.ok(snapshot.view instanceof DataView)
  assert.equal(snapshot.view.byteLength, 2)
  assert.equal(snapshot.view.getUint16(0), 0x0405)
})

test('HttpServer.create validates and forwards inherited HTTP options', () => {
  let received: unknown
  const routes: string[] = []
  resetModules({
    'http-server-service': {
      HttpServerService: class {
        port: number
        constructor(options: { port: number }) {
          received = options
          this.port = options.port
        }
        get(path: string) {
          routes.push(path)
        }
      },
    },
  })
  class Options {
    get port() {
      return 8080
    }
    get maxRequestBodyBytes() {
      return 256
    }
    get routes() {
      return [{ method: 'GET', path: '/health', handle() {} }]
    }
  }
  class InvalidOptions extends Options {
    get maxRequestBodyBytes() {
      return -1
    }
  }
  const { HttpServer } = createContext().connectivity
  expectError(HttpServer.create(new InvalidOptions()), 'http-invalid-options')
  const created = HttpServer.create(new Options())
  assert.ok(created.ok)
  const started = created.value.start()
  assert.ok(started.ok)
  assert.equal(started.value.port, 8080)
  assert.deepEqual(received, { port: 8080, maxRequestBodyBytes: 256, onNotFound: undefined })
  assert.deepEqual(routes, ['/health'])
})
