import assert from 'node:assert/strict'
import { registerHooks } from 'node:module'
import test from 'node:test'

const modules = new Map([
  ['piu/MC', 'data:text/javascript,export class Behavior {}'],
  ['face-state', new URL('./__tests__/ptt/face.js', import.meta.url).href],
  ['stackchan/ai', new URL('./__tests__/ptt/ai.js', import.meta.url).href],
  ['stackchan/voice', new URL('./__tests__/ptt/voice.js', import.meta.url).href],
  ['stackchan/voice/speech', new URL('./__tests__/ptt/speech.js', import.meta.url).href],
])
const hook = registerHooks({
  resolve(specifier, context, nextResolve) {
    return nextResolve(modules.get(specifier) ?? specifier, context)
  },
})
const { openCascadedMode } = await import('./cascaded.js')
hook.deregister()

function fixture({ closeSession = async () => {} } = {}) {
  const calls = []
  let button, onEvent
  const audio = { volume: 0.5 }
  const gains = []
  const balloons = []
  const detector = {}
  const close = openCascadedMode(
    {
      lifecycle: { closed: false },
      audio,
      input: {
        button: {
          a: {
            subscribe(listener) {
              button = listener
              return () => calls.push('unsubscribe')
            },
          },
        },
      },
      conversation: {
        PushToTalk: {
          create: () => ({
            ok: true,
            value: {
              detector,
              press: () => calls.push('press'),
              release: () => calls.push('release'),
            },
          }),
        },
        CascadedConversation: {
          create(options) {
            assert.equal(options.provider.turnDetector, detector)
            assert.ok(options.provider.stt && options.provider.agent && options.provider.tts)
            onEvent = options.onEvent
            return {
              ok: true,
              value: {
                async start() {
                  calls.push('start')
                  return {
                    ok: true,
                    value: {
                      setVolume: (gain) => gains.push(gain),
                      async close(options) {
                        assert.equal(options.mode, 'abort')
                        calls.push('close')
                        await closeSession()
                        return { ok: true }
                      },
                    },
                  }
                },
              },
            }
          },
        },
      },
      ui: {
        showBalloon: (text) => balloons.push(text),
        pauseFaceMotion: () => () => calls.push('resume face'),
      },
      face: {
        setEmotion() {},
        setMouthOpen() {},
      },
    },
    { ai: { token: 'fixture' } },
  )

  return { audio, gains, balloons, calls, close, button, onEvent }
}

test('physical push-to-talk uses the host capability and releases audio when the mode closes', async () => {
  const { calls, close, button, onEvent } = fixture()
  button({ pressed: true })
  await new Promise(setImmediate)
  button({ pressed: false })
  onEvent({ type: 'turn.ended' })
  button({ pressed: true })
  await new Promise(setImmediate)
  await close()
  button({ pressed: true })
  assert.deepEqual(calls, ['start', 'press', 'release', 'resume face', 'press', 'unsubscribe', 'close', 'release'])
})

test('Cascaded applies host mute and later volume changes before push-to-talk', async () => {
  const { audio, gains, close, button } = fixture()
  audio.volume = 0
  button({ pressed: true })
  await new Promise(setImmediate)
  assert.deepEqual(gains, [0])
  button({ pressed: false })
  audio.volume = 0.25
  button({ pressed: true })
  await new Promise(setImmediate)
  assert.deepEqual(gains, [0, 0.25])
  await close()
})

test('push-to-talk starts a fresh session after fatal cleanup finishes', async () => {
  const cleanup = Promise.withResolvers()
  const { balloons, calls, close, button, onEvent } = fixture({ closeSession: () => cleanup.promise })
  button({ pressed: true })
  await new Promise(setImmediate)
  onEvent({ type: 'error', code: 'provider_failed', fatal: true })
  button({ pressed: true })
  await new Promise(setImmediate)
  assert.deepEqual(calls, ['start', 'press', 'release', 'close'])
  assert.match(balloons.at(-1), /provider_failed/)
  cleanup.resolve()
  await new Promise(setImmediate)
  assert.deepEqual(calls.slice(-2), ['start', 'press'])
  await close()
})
