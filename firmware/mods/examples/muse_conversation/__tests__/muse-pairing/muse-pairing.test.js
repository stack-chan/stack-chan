import { AppController } from 'app-controller'
import { ChatStatusBar } from 'chat-status-bar'
import { localize, setLocalizationLanguage } from 'localization'
import { installMuseConversationUI } from 'muse-mod/ui'
import { Application, Container } from 'piu/MC'
import { assert, equal } from 'testing/assert'
import Timer from 'timer'

setLocalizationLanguage('ja')
const application = new Application(
  { face: new Container(), appBar: new ChatStatusBar() },
  { displayListLength: 8192, contents: [], Behavior: AppController },
)
const controller = application.behavior
const view = application.first.behavior
const drawerKey = 'muse:action'
const appId = 'muse-pairing'
const closeHandlers = []
const handlers = new Map()
const calls = []
let paired = false
let notify
let sendEvent
let balloon
const mouth = []
let phase = 'idle'
let finish
let buttonA
const network = { ready: Promise.resolve({ status: 'connected' }) }
const emit = (next, error) => {
  phase = next
  notify({ phase, error, name: 'MuseGadget-ABCDEF' })
}
installMuseConversationUI(
  {
    audio: { microphone: {}, volume: 1 },
    face: {
      setMouthOpen(value) {
        mouth.push(value)
      },
    },
    input: {
      button: {
        a: {
          subscribe(listener) {
            equal(buttonA, undefined, 'only one Button A listener')
            buttonA = listener
          },
        },
      },
    },
    connectivity: { network },
    lifecycle: { onClose: (handler) => closeHandlers.push(handler) },
    log: { warn: (message) => trace(`${message}\n`) },
    ui: {
      application,
      miniApps: controller.miniApps,
      closeDrawer: () => controller.closeDrawer(),
      hideBalloon() {
        balloon = undefined
      },
      showBalloon(message) {
        balloon = message
      },
      drawer: {
        addDrawerButton({ key, label, callback }) {
          handlers.set(key, { label, callback })
          controller.bindDrawerAction(key, callback)
          controller.addDrawerButton({ key, label })
          return {
            [Symbol.dispose]() {
              handlers.delete(key)
              controller.unbindDrawerAction(key)
              controller.removeDrawerButton(key)
            },
          }
        },
      },
    },
  },
  {
    isMusePaired: () => paired,
    createMuseConversationControl({ onState, onEvent }) {
      sendEvent = onEvent
      notify = onState
      return {
        snapshot: () => ({ phase }),
        async startPairing() {
          calls.push('pair')
          emit('pairing')
          return true
        },
        async confirmPairing() {
          calls.push('confirm')
          emit('pairing')
          return true
        },
        async savePairing() {
          calls.push('save')
          emit('pairing')
          return new Promise((resolve) => {
            finish = (error) => {
              if (phase !== 'pairing') return resolve(false)
              if (!error || error === 'pairing_auth_failed' || error === 'pairing_notify_failed') paired = true
              emit(error ? 'failed' : 'idle', error)
              resolve(!error)
            }
          })
        },
        async cancelPairing() {
          calls.push('cancel')
          emit('idle')
        },
        async start() {
          calls.push('start')
          emit('connecting')
          emit('ready')
          return true
        },
        async setTalking(pressed) {
          calls.push(pressed ? 'press' : 'release')
          return true
        },
        async end() {
          calls.push('end')
          emit('idle')
        },
        async close() {
          calls.push('close')
        },
      }
    },
  },
)

const frame = () => new Promise((resolve) => Timer.set(resolve, 80))

function find(name, root = view.main) {
  if (root.name === name) return root
  for (let child = root.first; child; child = child.next) {
    const match = find(name, child)
    if (match) return match
  }
}

function tap(button, drag = false) {
  assert(button?.active, 'button should be active')
  const x = button.x + button.width / 2
  const y = button.y + button.height / 2
  button.delegate('onTouchBegan', 0, x, y)
  if (drag) button.delegate('onTouchMoved', 0, x + 30, y)
  button.delegate('onTouchEnded', 0, x, y)
}

function expectStatus(key) {
  const status = find('status')
  assert(status, 'pairing status is rendered')
  equal(status.string, localize(`muse.${key}`), key)
  assert(status.y >= view.appBar.y + view.appBar.height, 'status clears the AppBar')
  equal(status.width, view.appBar.width, 'host safe area is applied exactly once')
}

function expectMenu(label) {
  equal(handlers.size, 1, 'exactly one primary drawer action')
  equal(handlers.get(drawerKey).label, localize(`muse.${label}`), label)
  equal(controller.miniApps.list().length, 1, 'exactly one launcher item')
  equal(controller.miniApps.list()[0].title, localize('muse.pair'), 'launcher pairing label')
}

async function openFromDrawer() {
  controller.openDrawer()
  await frame()
  tap(find(drawerKey, view.drawer))
  await frame()
}

async function openFromLauncher() {
  controller.onFaceTouch()
  const apps = find('appsButton', view.appBar)
  assert(apps.visible, 'Muse makes the launcher visible on the face')
  tap(apps)
  await frame()
  const row = find(`miniApp:${appId}`)
  assert(row.y >= view.appBar.y + view.appBar.height, 'Muse entry clears the AppBar')
  tap(row)
  await frame()
}

async function toReview() {
  expectStatus('waiting')
  equal(find('deviceName').string, 'MuseGadget-ABCDEF', 'advertised device name')
  assert(!find('museAdvance'), 'wait for phone request')
  emit('confirm')
  await frame()
  expectStatus('request')
  tap(find('museAdvance'), true)
  expectStatus('request')
  tap(find('museAdvance'))
  await frame()
  expectStatus('receiving')
  emit('review')
  await frame()
  expectStatus('review')
}

async function run() {
  expectMenu('pair')
  await openFromDrawer()
  await toReview()
  tap(find('museLeave'))
  await frame()
  equal(view.main, view.faceMain, 'cancel returns to face')
  assert(calls.includes('cancel') && !calls.includes('save'), 'cancel releases without saving')
  expectMenu('pair')

  await openFromLauncher()
  emit('failed', 'pairing_failed')
  await frame()
  expectStatus('interrupted')
  tap(find('backButton', view.appBar))
  await frame()
  expectMenu('pair')

  await openFromLauncher()
  await toReview()
  let online
  network.ready = new Promise((resolve) => {
    online = resolve
  })
  tap(find('museAdvance'))
  await frame()
  tap(find('museLeave'))
  network.ready = Promise.resolve({ status: 'connected' })
  online({ status: 'connected' })
  await frame()
  assert(!calls.includes('save'), 'network readiness cannot save after cancellation')

  await openFromLauncher()
  await toReview()
  network.ready = Promise.resolve({ status: 'disconnected' })
  tap(find('museAdvance'))
  await frame()
  expectStatus('offline')
  assert(!calls.includes('save'), 'offline device cannot save')
  tap(find('museLeave'))
  await frame()
  network.ready = Promise.resolve({ status: 'connected' })

  await openFromLauncher()
  await toReview()
  tap(find('museAdvance'))
  await frame()
  expectStatus('saving')
  tap(find('backButton', view.appBar))
  await frame()
  equal(calls.at(-1), 'cancel', 'leaving releases the pending connection')
  finish()
  await frame()
  equal(view.main, view.faceMain, 'late save completion leaves the face visible')

  for (const [error, result] of [
    ['pairing_wifi_unavailable', 'offline'],
    ['pairing_save_failed', 'storage'],
    ['pairing_auth_failed', 'auth'],
    ['pairing_notify_failed', 'notifyFailed'],
    [undefined, 'done'],
  ]) {
    await openFromLauncher()
    await toReview()
    const saveButton = find('museAdvance')
    const saves = calls.filter((call) => call === 'save').length
    tap(saveButton)
    assert(!find('museAdvance'), 'save disappears before a second tap')
    await frame()
    equal(calls.filter((call) => call === 'save').length, saves + 1, 'save only once')
    expectStatus('saving')
    assert(!find('museLeave') && !find('museAdvance'), 'no actions while saving')
    finish(error)
    await frame()
    expectStatus(result)
    equal(find('museLeave').content('label').string, localize('muse.close'), 'close instead of cancel')
    tap(find('museLeave'))
    await frame()
    expectMenu(paired ? 'start' : 'pair')
  }

  await openFromDrawer()
  expectMenu('end')
  buttonA({ pressed: true })
  emit('ready')
  emit('listening')
  buttonA({ pressed: false })
  emit('thinking')
  equal(calls.filter((call) => call === 'press' || call === 'release').join(','), 'press,release', 'A button PTT')
  emit('speaking')
  const quiet = { type: 'output.level', value: 0.001 }
  sendEvent(quiet)
  sendEvent(quiet)
  equal(mouth.join(','), '1', 'quiet speech opens the mouth immediately')
  await new Promise((resolve) => Timer.set(resolve, 620))
  equal(mouth.join(','), '1,0,1', 'one mouth timer alternates through sustained speech')
  sendEvent({ type: 'output.level', value: 0 })
  equal(mouth.at(-1), 0, 'silence closes mouth')
  sendEvent(quiet)
  sendEvent({ type: 'turn.ended' })
  equal(mouth.at(-1), 0, 'turn completion closes mouth')
  sendEvent(quiet)
  emit('ready')
  sendEvent(quiet)
  const stopped = mouth.length
  await new Promise((resolve) => Timer.set(resolve, 320))
  equal(mouth.length, stopped, 'no mouth timer or late levels after speech')
  equal(mouth.at(-1), 0, 'interruption closes mouth')
  sendEvent({ type: 'error', code: 'provider_failed', fatal: false })
  equal(balloon, localize('muse.retryTurn'), 'recoverable errors explain how to retry')
  buttonA({ pressed: true })
  buttonA({ pressed: false })
  equal(calls.slice(-2).join(','), 'press,release', 'PTT remains available after a failed turn')
  const pairCount = calls.filter((call) => call === 'pair').length
  await openFromLauncher()
  expectStatus('busy')
  equal(calls.filter((call) => call === 'pair').length, pairCount, 'no pairing transport while a call is open')
  tap(find('museLeave'))
  await frame()
  await openFromDrawer()
  expectMenu('start')
  await openFromLauncher()
  expectStatus('waiting')
  while (closeHandlers.length) await closeHandlers.pop()()
  equal(controller.miniApps.list().length, 0, 'MOD close removes launcher entry')
  equal(view.main, view.faceMain, 'MOD close returns to face')
  equal(calls.at(-1), 'close', 'MOD close shuts down the provider')
  equal(handlers.size, 0, 'MOD close removes the drawer button')
  sendEvent({ type: 'error', code: 'provider_failed', fatal: false })
  equal(balloon, undefined, 'late events do not restore UI after close')
  trace('@@STACKCHAN_TEST:PASS@@\n')
}

run().catch((error) => {
  trace(`${String(error)}\n`)
  trace('@@STACKCHAN_TEST:FAIL@@\n')
})
