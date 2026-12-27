import { openCascadedMode } from 'ai-conversation-cascaded'
import { createModeController } from 'ai-conversation-modes'
import * as Piu from 'piu/MC'
import { assert, equal } from 'testing/assert'
import Timer from 'timer'

const { Application } = /** @type {any} */ (Piu)
const simulatorScreen = /** @type {any} */ (screen)
const app = new Application(null, { width: 320, height: 240 })
const settle = () => new Promise((resolve) => Timer.set(resolve, 1))
const events = []
let finishStart, finishClose, onEvent, facePaused
const mouth = []
const talk = {
  detector: {},
  press: () => events.push('press'),
  release: () => events.push('release'),
}
const context = {
  input: {},
  lifecycle: { closed: false },
  conversation: {
    PushToTalk: { create: () => ({ ok: true, value: talk }) },
    CascadedConversation: {
      create(options) {
        equal(options.provider.turnDetector, talk.detector)
        onEvent = options.onEvent
        return {
          ok: true,
          value: {
            start() {
              return new Promise((resolve) => {
                finishStart = () =>
                  resolve({
                    ok: true,
                    value: {
                      close() {
                        events.push('closing')
                        return new Promise((resolve) => {
                          finishClose = () => {
                            events.push('closed')
                            resolve({ ok: true })
                          }
                        })
                      },
                    },
                  })
              })
            },
          },
        }
      },
    },
  },
  ui: {
    addEffect: (effect) => app.add(effect),
    removeEffect: (effect) => app.remove(effect),
    pauseFaceMotion() {
      facePaused = true
      return () => {
        facePaused = false
      }
    },
    showBalloon() {},
  },
  face: {
    setEmotion() {},
    setMouthOpen: (value) => mouth.push(value),
  },
}

const modes = createModeController(
  (mode) => {
    if (mode === 'cascaded')
      return openCascadedMode(/** @type {any} */ (context), /** @type {any} */ ({ ai: { token: 'test' } }))
    events.push('live selected')
    return () => events.push('live closed')
  },
  (error) => {
    throw error
  },
)
await modes.select('cascaded')
const touch = app.first
equal(touch.name, 'ai-push-to-talk')
await settle()
assert(touch.y >= 56 && touch.x > 24)
assert(touch.y + touch.height <= app.height - 32)
const x = touch.x + 10
const y = touch.y + 10
simulatorScreen.context.onTouchBegan(0, x, y, 0)
simulatorScreen.context.onTouchEnded(0, x, y, 1)
finishStart()
await settle()
equal(events.length, 0, 'a release during startup must not record later')
simulatorScreen.context.onTouchBegan(0, x, y, 2)
await settle()
equal(events[0], 'press')
touch.behavior.onTouchCancelled(touch, 0)
equal(events[1], 'release')
assert(facePaused)
onEvent({ type: 'turn.started' })
onEvent({ type: 'output.level', value: 0.005 })
assert(mouth.at(-1) > 0)
onEvent({ type: 'turn.ended' })
equal(mouth.at(-1), 0)
equal(facePaused, false)
simulatorScreen.context.onTouchEnded(0, x, y, 3)
simulatorScreen.context.onTouchBegan(0, x, y, 4)
await settle()
equal(events.at(-1), 'press')
const switching = modes.select('live')
await settle()
assert(!touch.container)
equal(events.at(-1), 'release')
assert(!events.includes('live selected'))
finishClose()
await switching
equal(events.at(-2), 'closed')
equal(events.at(-1), 'live selected')
await modes.close()
equal(events.at(-1), 'live closed')
trace('@@STACKCHAN_TEST:PASS@@\n')
