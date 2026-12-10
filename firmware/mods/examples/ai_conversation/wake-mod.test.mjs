import assert from 'node:assert/strict'
import { registerHooks } from 'node:module'
import test from 'node:test'
import { createRealtimePerformanceScope, createRealtimeQoS } from '../../../host/app/realtime-qos.ts'
import { Emotion } from '../../../host/modules/ui/state/face-state.ts'
import { err, ok } from '../../../host/modules/util/result.ts'

const scopeKey = '__openaiLiveWakeFixture'
const fromFixture = (source) => `data:text/javascript,${encodeURIComponent(source.replaceAll('FIXTURE', scopeKey))}`
const exportsBySpecifier = new Map([
  ['mod-kit', fromFixture('export const defineMod = (definition) => definition')],
  ['ai-conversation-modes', new URL('./modes.js', import.meta.url).href],
  ['ai-conversation-cascaded', fromFixture('export const openCascadedMode = () => globalThis.FIXTURE.openCascaded()')],
  ['ai-conversation-live', new URL('./live.js', import.meta.url).href],
  [
    'modules',
    fromFixture(
      'export default { has: (name) => globalThis.FIXTURE.modules.has(name), importNow: (name) => globalThis.FIXTURE.modules.get(name) }',
    ),
  ],

  [
    'stackchan/voice/available-conversations',
    new URL('../../../host/modules/voice/available-conversations.ts', import.meta.url).href,
  ],
  [
    'stackchan/voice/cascaded',
    fromFixture('export function createCascadedConversation() {}; export function createPushToTalk() {}'),
  ],
  ['stackchan/voice/pipeline', fromFixture('export function createConversationPipeline() {}')],
  ['stackchan/voice/scope', fromFixture('export function createVoiceScope() { return { signal: {}, abort() {} } }')],
  [
    'stackchan/voice/media',
    fromFixture(
      'export const readSource = (...args) => globalThis.FIXTURE.modules.get("stackchan/voice/media").readSource(...args)',
    ),
  ],
  [
    'stackchan/voice/wake-conversation',
    new URL('../../../host/modules/voice/wake-conversation.ts', import.meta.url).href,
  ],
  ['stackchan/voice/wake-audio', new URL('../../../host/modules/voice/wake-audio.ts', import.meta.url).href],
  [
    'stackchan/voice',
    fromFixture(
      'export { getLiveConversation, getWakeWordSupport } from "stackchan/voice/available-conversations"; export const ConversationPipeline = { create: (options) => globalThis.FIXTURE.createPipeline(options) };',
    ),
  ],
  ['face-state', new URL('../../../host/modules/ui/state/face-state.ts', import.meta.url).href],
  ['stackchan-result', new URL('../../../host/modules/util/result.ts', import.meta.url).href],
  ['stackchan-util', fromFixture('export const wait = (ms) => globalThis.FIXTURE.wait(ms)')],
  ['ai-conversation-decisions-reactions', new URL('./decisions-reactions.js', import.meta.url).href],
  ['ai-conversation-session', new URL('./session.js', import.meta.url).href],
])
const hook = registerHooks({
  resolve(specifier, context, nextResolve) {
    return nextResolve(exportsBySpecifier.get(specifier) ?? specifier, context)
  },
})
test.after(() => hook.deregister())

test('the classic host exposes all standard voice factories without loading optional providers', async () => {
  const voice = await import('../../../host/modules/voice/index-classic.ts')
  assert.equal(voice.getLiveConversation(undefined, {}), undefined)
  assert.equal(voice.getWakeWordSupport(undefined, {}), undefined)
  assert.equal(voice.getLocalTTS(), undefined)
  for (const factory of [voice.CascadedConversation, voice.ConversationPipeline, voice.PushToTalk, voice.VoiceScope])
    assert.equal(typeof factory.create, 'function')
})

const names = { wake: 'openai-live:wake', session: 'openai-live:session', mute: 'openai-live:mute' }
const settle = () => new Promise((resolve) => setImmediate(resolve))
let nextId = 0
async function fixture({
  decisionsReactions = false,
  wait = () => Promise.resolve(),
  hasDetector = true,
  hasLiveAudio = true,
  poseFailure,
  apiKey = 'test-only',
  hostToken,
  cascadedOpenError,
  pendingNetwork,
  pendingDetectorClaim,
  lostRelease = false,
  uiPerformance = false,
  realtimePerformance = false,
  pendingConversationClose,
  legacyVoice = false,
} = {}) {
  const events = [],
    buttons = new Map(),
    states = new Map(),
    balloons = [],
    emotions = [],
    motion = [],
    mouth = [],
    faceMotion = [],
    motionResults = []
  const format = { encoding: 'pcm_s16le', sampleRate: 16000, channels: 1 }
  let owner, read, readError, conversation, pipelineEvent, activeBalloon
  const modules = new Map([
    [
      'realtimeConversation',
      {
        LiveConversation: {
          create(options) {
            conversation = options
            return options
          },
        },
      },
    ],
    [
      'network-power',
      {
        acquireLowLatency() {
          if (realtimePerformance) events.push('direct network-power acquired')
          return { close() {} }
        },
      },
    ],
    ['mod/config', { openaiLive: { apiKey, decisionsReactions } }],
    ['stackchan/voice/wake-provider', await import('../../../host/modules/voice/wake-provider.ts')],
    [
      'stackchan/voice/media',
      {
        readSource(input, consumer, onError) {
          assert.equal(input.format, format)
          read = consumer
          readError = onError
          return {
            close() {
              events.push('detached')
            },
          }
        },
      },
    ],
  ])
  if (uiPerformance)
    modules.set('stackchan/realtime-ui-performance', {
      acquire() {
        events.push('UI scheduler acquired')
        return () => events.push('UI scheduler released')
      },
    })
  if (hasDetector)
    modules.set('wakeword-wakenet', {
      default: class {
        start() {
          events.push('detector start')
        }
        detect(bytes) {
          return bytes[0] === 1
        }
        close() {
          events.push('detector close')
        }
      },
    })
  const runtime = {
    async acquire() {
      if (pendingDetectorClaim) await pendingDetectorClaim
      assert.equal(owner, undefined, 'detector must receive exclusive ownership')
      owner = 'detector'
      events.push('waiting audio')
      return {
        input: { format },
        close() {
          assert.equal(owner, 'detector')
          if (lostRelease) throw new Error('unconfirmed native release')
          owner = undefined
          events.push('waiting released')
        },
      }
    },
  }
  globalThis[scopeKey] = {
    modules,
    wait,
    openCascaded() {
      if (cascadedOpenError) throw cascadedOpenError
      assert.equal(owner, undefined, 'Live must release before Cascaded starts')
      owner = 'cascaded'
      events.push('cascaded started')
      return () => {
        owner = undefined
        events.push('cascaded released')
      }
    },
    createPipeline(options) {
      assert.equal(owner, undefined, 'local detector must release before conversation dispatch')
      assert.deepEqual(Object.keys(options).sort(), ['conversation', 'mediaBudget', 'microphone', 'onEvent', 'speaker'])
      pipelineEvent = options.onEvent
      events.push('conversation created')
      return {
        setVolume() {},
        async setMicrophoneMuted() {},
        start() {
          owner = 'conversation'
          events.push('conversation started')
        },
        async close() {
          if (pendingConversationClose) await pendingConversationClose
          owner = undefined
          events.push('conversation released')
          return { remoteFinalization: 'confirmed' }
        },
      }
    },
  }
  if (hasLiveAudio) globalThis.amp = Object.create(null)
  else delete globalThis.amp
  globalThis.trace = () => {}
  const currentVoice = exportsBySpecifier.get('stackchan/voice')
  if (legacyVoice) {
    exportsBySpecifier.set(
      'stackchan/voice',
      fromFixture(
        'export const ConversationPipeline = { create: (options) => globalThis.FIXTURE.createPipeline(options) };',
      ),
    )
  }
  let mod, close
  try {
    mod = legacyVoice ? await import(`./live.js?test=${++nextId}`) : await import('./mod.js')
  } finally {
    exportsBySpecifier.set('stackchan/voice', currentVoice)
  }
  const performanceScope = realtimePerformance
    ? createRealtimePerformanceScope(
        createRealtimeQoS({
          acquire(mode) {
            events.push(`QoS acquired:${mode}`)
            return {
              release() {
                events.push(`QoS released:${mode}`)
              },
            }
          },
        }),
      )
    : undefined
  const context = {
    lifecycle: {
      closed: false,
      onClose: (cleanup) => {
        close = cleanup
      },
    },
    face: { setEmotion: (emotion) => emotions.push(emotion), setMouthOpen: (value) => mouth.push(value) },
    conversation: { openRealtimePerformance: performanceScope?.open },
    motion: {
      pose: { body: { position: { x: 0, y: 0, z: 0 }, rotation: { y: 0, p: 0, r: 0 } } },
      async withTemporaryTorque(move) {
        motion.push('torque on')
        let step = 0
        try {
          const result = await move(async (pose) => {
            motion.push(pose)
            return ++step === poseFailure ? err({ code: 'motion_failed', message: 'pose failed' }) : ok(undefined)
          })
          motionResults.push(result)
          return result
        } finally {
          motion.push('torque off')
        }
      },
    },
    audio: { microphone: { runtime }, speaker: { runtime } },
    connectivity: { network: { ready: pendingNetwork ?? Promise.resolve({ status: 'connected' }) } },
    ui: {
      closeDrawer() {},
      pauseFaceMotion() {
        faceMotion.push('pause')
        return () => faceMotion.push('release')
      },
      drawer: {
        addDrawerButton(button) {
          buttons.set(button.key, button)
          states.set(button.key, button.value ?? button.initialState)
          return { [Symbol.dispose]: () => buttons.delete(button.key) }
        },
        setDrawerButtonState(key, value) {
          states.set(key, value)
        },
      },
      showBalloon(text) {
        balloons.push(text)
        const handle = {
          [Symbol.dispose]() {
            if (activeBalloon === handle) activeBalloon = undefined
          },
          text,
        }
        activeBalloon = handle
        return handle
      },
    },
  }
  if (legacyVoice) {
    close = mod.openLiveMode(context, { apiKey })
  } else {
    mod.default.setup(context, { config: { ai: { token: hostToken } } })
    await select('live')
  }
  function select(mode) {
    const key = 'ai-conversation:mode'
    states.set(key, mode)
    return buttons.get(key).callback(mode)
  }
  return {
    activeBalloon: () => activeBalloon?.text,
    events,
    states,
    buttons,
    balloons,
    emotions,
    motion,
    mouth,
    faceMotion,
    motionResults,
    level: (value) => pipelineEvent({ type: 'output.level', value }),
    conversation: () => conversation,
    fire: (name) => buttons.get(names[name]).callback(),
    wake: () => read(new Uint8Array([1, 0])),
    fault: () => readError(new Error('detector fault')),
    remoteClose: () => conversation.onStateChanged('closed'),
    remoteError: () => conversation.onError(new Error('transport error')),
    select,
    shutdown: () => close?.(),
  }
}

test('exact MOD waits for opt-in and releases listening before existing conversation can start', async () => {
  const f = await fixture()
  assert.deepEqual(f.events, [])
  assert.equal(f.states.get(names.wake), false)
  f.fire('wake')
  await settle()
  assert.deepEqual(f.events, ['waiting audio', 'detector start'])
  f.wake()
  await settle()
  assert.deepEqual(f.events, [
    'waiting audio',
    'detector start',
    'detached',
    'detector close',
    'waiting released',
    'conversation created',
    'conversation started',
  ])
  assert.equal(f.balloons.at(-1), '話しかけてください')
  f.fire('session')
  await settle()
  assert.equal(f.states.get(names.wake), false)
  assert.equal(f.events.at(-1), 'conversation released')
  await f.shutdown()
})

test('natural acknowledged conversation end rearms; explicit waiting mute clears local owner', async () => {
  const f = await fixture()
  f.fire('wake')
  await settle()
  f.fire('session')
  await settle()
  f.remoteClose()
  await settle()
  assert.deepEqual(f.events.slice(-3), ['conversation released', 'waiting audio', 'detector start'])
  f.fire('mute')
  await settle()
  assert.equal(f.states.get(names.wake), false)
  assert.equal(f.events.at(-1), 'waiting released')
  await f.shutdown()
})

test('the Live adapter shows a warning when the host lacks the provider export', async () => {
  const legacy = await fixture({ legacyVoice: true })
  const unsupported = await fixture({ hasLiveAudio: false })
  assert.equal(legacy.buttons.size, 0)
  assert.equal(legacy.balloons.length, 1)
  assert.match(legacy.balloons[0], /更新/)
  assert.notDeepEqual(legacy.balloons, unsupported.balloons)
  await legacy.shutdown()
  await unsupported.shutdown()
})

test('host with no Live audio exposes a warning and no conversation controls', async () => {
  const f = await fixture({ hasLiveAudio: false })
  assert.deepEqual([...f.buttons.keys()], ['ai-conversation:mode'])
  assert.deepEqual(f.balloons, ['OpenAI WebRTC 対応ホストが必要です'])
  await f.shutdown()
})

test('unsupported host and missing safe configuration do not get a wake toggle', async () => {
  for (const options of [{ hasDetector: false }, { apiKey: '' }]) {
    const f = await fixture(options)
    assert.ok(!f.buttons.has(names.wake))
    assert.ok(f.buttons.has(names.session))
    f.fire('session')
    await settle()
    if (options.apiKey === '') assert.deepEqual(f.events, [])
    else assert.equal(f.events.at(-1), 'conversation started')
    await f.shutdown()
  }
})

test('wake-initiated pending network can be stopped without waiting or reconnecting later', async () => {
  let connect
  const f = await fixture({
    pendingNetwork: new Promise((resolve) => {
      connect = resolve
    }),
  })
  f.fire('wake')
  await settle()
  f.wake()
  await settle()
  assert.equal(f.events.at(-1), 'waiting released')
  f.fire('session')
  await settle()
  connect({ status: 'connected' })
  await settle()
  assert.equal(f.states.get(names.wake), false)
  assert.ok(!f.events.includes('conversation created'))
  await f.shutdown()
})

const inputTranscript = 'session.input_transcript.delta'
const outputTranscript = 'session.output_transcript.delta'

function transcript(conversation, type, id, end) {
  conversation.onDecisionEvent({ type, event_id: id, delta: 'test', start_ms: end - 100, end_ms: end })
}

function decision(conversation, type, id, { expression, gesture, delegation = null }) {
  const answers = [
    { type: 'choice', name: 'expression', choice: expression },
    { type: 'choice', name: 'gesture', choice: gesture },
  ]
  conversation.onDecisionEvent({
    type: 'decision.event',
    delegation_id: delegation,
    trigger_id: 'trigger',
    source_event_type: type,
    source_event_id: id,
    event: { type: 'decision.completed', decision: { answers } },
  })
}

test('Decisions opt-in adds transcript triggers alongside Responses delegation', async () => {
  for (const decisionsReactions of [false, true]) {
    const f = await fixture({ decisionsReactions })
    f.fire('session')
    await settle()
    const conversation = f.conversation()
    assert.equal(conversation.delegation.kind, 'hosted')
    assert.equal(conversation.delegation.model, 'gpt-6-luna')
    if (decisionsReactions)
      assert.deepEqual(
        conversation.triggers.map(({ type, event_type }) => [type, event_type]),
        [
          ['decisions', inputTranscript],
          ['decisions', outputTranscript],
        ],
      )
    else {
      assert.equal(conversation.triggers, undefined)
      assert.equal(conversation.onDecisionEvent, undefined)
    }
    await f.shutdown()
  }
})

test('reactions use matched Decisions results and ignore stale, duplicate and closed-session events', async () => {
  const f = await fixture({ decisionsReactions: true })
  f.fire('session')
  await settle()
  const conversation = f.conversation()
  transcript(conversation, inputTranscript, 'recent', 400)
  transcript(conversation, inputTranscript, 'older', 200)
  decision(conversation, outputTranscript, 'recent', { expression: 'sad' })
  decision(conversation, inputTranscript, 'unknown', { expression: 'sad' })
  decision(conversation, inputTranscript, 'recent', { expression: 'sad', delegation: 'other' })
  decision(conversation, inputTranscript, 'recent', { expression: 'constructor', gesture: 'shake' })
  assert.deepEqual(f.emotions, [])
  decision(conversation, inputTranscript, 'recent', { expression: 'happy' })
  decision(conversation, inputTranscript, 'older', { expression: 'sad', gesture: 'nod' })
  decision(conversation, inputTranscript, 'recent', { expression: 'sad', gesture: 'nod' })
  assert.deepEqual(f.emotions, [Emotion.HAPPY])
  assert.deepEqual(f.motion, [])
  transcript(conversation, outputTranscript, 'reply', 500)
  transcript(conversation, inputTranscript, 'new-input', 520)
  transcript(conversation, outputTranscript, 'next-reply', 540)
  conversation.onDecisionEvent(null)
  decision(conversation, inputTranscript, 'new-input', { expression: 'sad' })
  decision(conversation, outputTranscript, 'reply', { expression: 'concerned' })
  assert.deepEqual(f.emotions, [Emotion.HAPPY, Emotion.DOUBTFUL])
  await f.shutdown()
  transcript(conversation, outputTranscript, 'late', 600)
  decision(conversation, outputTranscript, 'late', { expression: 'happy', gesture: 'nod' })
  assert.deepEqual(f.emotions, [Emotion.HAPPY, Emotion.DOUBTFUL, Emotion.NEUTRAL])
  assert.deepEqual(f.motion, [])
})

test('a nod returns to the original pose and releases torque when the session stops', async () => {
  let releaseStep
  const f = await fixture({
    decisionsReactions: true,
    wait: () =>
      releaseStep === undefined
        ? new Promise((resolve) => {
            releaseStep = resolve
          })
        : Promise.resolve(),
  })
  f.fire('session')
  await settle()
  const conversation = f.conversation()
  transcript(conversation, inputTranscript, 'first', 100)
  decision(conversation, inputTranscript, 'first', { gesture: 'nod' })
  await settle()
  assert.equal(f.motion[0], 'torque on')
  assert.equal(f.motion.length, 2)
  assert.ok(f.motion[1].rotation.p > 0)
  transcript(conversation, outputTranscript, 'second', 200)
  decision(conversation, outputTranscript, 'second', { gesture: 'nod' })
  let closed = false
  const closing = f.shutdown().then(() => {
    closed = true
  })
  await settle()
  assert.equal(closed, false)
  assert.equal(f.motion.length, 2)
  releaseStep()
  await closing
  assert.deepEqual(f.motion.slice(2), [
    { position: { x: 0, y: 0, z: 0 }, rotation: { y: 0, p: 0, r: 0 } },
    'torque off',
  ])
})

test('a Result failure from the nod pose is reported after attempting to restore and release torque', async () => {
  const f = await fixture({ decisionsReactions: true, poseFailure: 1 })
  f.fire('session')
  await settle()
  const conversation = f.conversation()
  transcript(conversation, inputTranscript, 'first', 100)
  decision(conversation, inputTranscript, 'first', { gesture: 'nod' })
  await settle()
  assert.deepEqual(f.motionResults, [err({ code: 'motion_failed', message: 'pose failed' })])
  assert.equal(f.motion[0], 'torque on')
  assert.ok(f.motion[1].rotation.p > 0)
  assert.equal(f.motion[2].rotation.p, 0)
  assert.equal(f.motion[3], 'torque off')
  await f.shutdown()
})

test('a runtime detector fault disarms, then manual start remains available after positive release', async () => {
  const f = await fixture()
  f.fire('wake')
  await settle()
  f.fault()
  await settle()
  assert.equal(f.states.get(names.wake), false)
  assert.equal(f.events.at(-1), 'waiting released')
  f.fire('session')
  await settle()
  assert.equal(f.events.at(-1), 'conversation started')
  await f.shutdown()
})

test('unconfirmed detector close does not start a replacement even via the manual drawer', async () => {
  const f = await fixture({ lostRelease: true })
  f.fire('wake')
  await settle()
  f.wake()
  await settle()
  assert.equal(f.states.get(names.wake), false)
  assert.equal(f.balloons.at(-1), '音声の解放を確認できません')
  f.fire('session')
  await settle()
  assert.ok(!f.events.includes('conversation created'))
  await f.select('cascaded')
  assert.ok(!f.events.includes('cascaded started'))
  await assert.rejects(f.shutdown(), /release unconfirmed/)
})

test('late proven no-claim after manual handoff does not leave a stale Wake drawer toggle', async () => {
  let rejectClaim
  const f = await fixture({
    pendingDetectorClaim: new Promise((_resolve, reject) => {
      rejectClaim = reject
    }),
  })
  f.fire('wake')
  await settle()
  assert.equal(f.states.get(names.wake), true)
  f.fire('session')
  rejectClaim(Object.assign(new Error('already owned by host'), { code: 'device_busy' }))
  await settle()
  assert.deepEqual(f.events, ['conversation created', 'conversation started'])
  assert.equal(f.states.get(names.wake), false)
  f.remoteClose()
  await settle()
  assert.equal(f.events.at(-1), 'conversation released')
  assert.equal(f.states.get(names.wake), false)
  await f.shutdown()
})

test('standard output level events drive lip sync and close resets it', async () => {
  const f = await fixture()
  f.fire('session')
  await settle()
  f.level(1000 / 32768)
  f.level(2000 / 32768)
  assert.deepEqual(f.mouth, [0.5], 'level updates faster than 100 ms do not increase draw load')
  assert.deepEqual(f.faceMotion, ['pause'])
  await f.shutdown()
  assert.deepEqual(f.mouth, [0.5, 0])
  assert.deepEqual(f.faceMotion, ['pause', 'release'])
})

test('host performance follows connection and teardown without direct network-power calls', async () => {
  for (const close of ['shutdown', 'remoteClose', 'remoteError']) {
    let finish
    const f = await fixture({
      realtimePerformance: true,
      uiPerformance: true,
      pendingConversationClose: new Promise((resolve) => {
        finish = resolve
      }),
    })
    assert.deepEqual(f.events, [])
    f.fire('session')
    await settle()
    assert.deepEqual(f.events, [
      'QoS acquired:realtime-connecting',
      'conversation created',
      'conversation started',
      'QoS acquired:realtime-conversation',
      'QoS released:realtime-connecting',
    ])
    const closing = f[close]()
    await settle()
    assert.equal(f.events.at(-1), 'QoS released:realtime-connecting')
    finish()
    await closing
    await settle()
    assert.deepEqual(f.events.slice(-2), ['conversation released', 'QoS released:realtime-conversation'])
    assert.ok(!f.events.includes('direct network-power acquired'))
    await f.shutdown()
  }
})

test('switching modes waits for Live audio release and disposes the old controls', async () => {
  let release
  const f = await fixture({
    pendingConversationClose: new Promise((resolve) => {
      release = resolve
    }),
  })
  f.fire('session')
  await settle()
  const switching = f.select('cascaded')
  await settle()
  assert.equal(f.buttons.has(names.session), false)
  assert.equal(f.events.at(-1), 'conversation started')
  release()
  await switching
  assert.deepEqual(f.events.slice(-2), ['conversation released', 'cascaded started'])
  await f.select('live')
  assert.equal(f.events.at(-1), 'cascaded released')
  assert.equal(f.buttons.has(names.session), true)
  await f.shutdown()
  assert.equal(f.buttons.has(names.session), false)
})

test('scope close supersedes a mode switch while Live audio is closing', async () => {
  let release
  const f = await fixture({
    pendingConversationClose: new Promise((resolve) => {
      release = resolve
    }),
  })
  f.fire('session')
  await settle()
  const switching = f.select('cascaded')
  await settle()
  const closing = f.shutdown()
  release()
  await Promise.all([switching, closing])
  assert.equal(f.events.at(-1), 'conversation released')
  assert.ok(!f.events.includes('cascaded started'))
})

test('blank local Live keys preserve the host token and a configured local key takes precedence', async () => {
  for (const [apiKey, expected] of [
    ['', 'host-token'],
    ['   ', 'host-token'],
    ['local-token', 'local-token'],
  ]) {
    const f = await fixture({ apiKey, hostToken: 'host-token' })
    f.fire('session')
    await settle()
    assert.equal(f.conversation()?.apiKey, expected)
    await f.shutdown()
  }
})

test('the Drawer falls back to Off when a mode returns no cleanup or throws', async () => {
  const f = await fixture({ hasLiveAudio: false, cascadedOpenError: new Error('open failed') })
  assert.equal(f.states.get('ai-conversation:mode'), 'off')
  await f.select('cascaded')
  assert.equal(f.states.get('ai-conversation:mode'), 'off')
  assert.equal(f.balloons.at(-1), 'Could not switch conversation mode')
  await f.shutdown()
})

test('switching Live to Off dismisses the wake-word listening balloon', async () => {
  const f = await fixture()
  f.fire('wake')
  await settle()
  assert.match(f.activeBalloon(), /Hi, Stack Chan/)
  await f.select('off')
  await settle()
  assert.equal(f.activeBalloon(), undefined)
  assert.equal(f.events.at(-1), 'waiting released')
  await f.shutdown()
})

test('the MOD distinguishes OpenAI standby from local wake and keeps mute through resume', async () => {
  const f = await fixture()
  f.fire('session')
  await settle()
  const live = f.conversation()
  live.onStandbyChanged(true)
  assert.equal(f.balloons.at(-1), 'OpenAI 待機中・マイク送信中')
  assert.equal(f.states.get(names.session), true)
  f.fire('mute')
  await settle()
  assert.equal(f.states.get(names.mute), true)
  assert.equal(f.balloons.at(-1), 'OpenAI 待機中・ミュート中')
  live.onStandbyChanged(false)
  assert.equal(f.balloons.at(-1), 'OpenAI 会話中')
  assert.equal(f.states.get(names.mute), true)
  f.fire('session')
  await settle()
  const label = f.balloons.at(-1)
  live.onStandbyChanged(true)
  assert.equal(f.balloons.at(-1), label)
  await f.shutdown()
})
