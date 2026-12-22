import type { MiniAppContext, StackchanContext } from 'capabilities'
import { ChatStatusBarState } from 'chat-status-bar'
import { localize } from 'localization'
import { createPairingScreen, type PairingStep } from 'muse-mod/pairing-screen'
import { Style } from 'piu/MC'
import { RollingTextLines } from 'rolling-text-lines'
import type { createMuseConversationControl, isMusePaired, MuseConversationState } from 'stackchan/muse-conversation'
import Timer from 'timer'
import { UI } from 'ui-theme'

const appId = 'muse-pairing'
const drawerKey = 'muse:action'
const idleStates = ['idle', 'unpaired', 'failed'] as const
const statusBarStates: Partial<Record<MuseConversationState['phase'], ChatStatusBarState>> = {
  connecting: ChatStatusBarState.CONNECTING,
  ready: ChatStatusBarState.CONNECTED,
  listening: ChatStatusBarState.SPEAKING,
  thinking: ChatStatusBarState.WAITING,
  speaking: ChatStatusBarState.LISTENING,
  failed: ChatStatusBarState.FAILED,
}

export type MuseProvider = Readonly<{
  createMuseConversationControl: typeof createMuseConversationControl
  isMusePaired: typeof isMusePaired
}>

export function installMuseConversationUI(robot: StackchanContext, provider: MuseProvider) {
  const microphone = robot.audio.microphone
  if (!microphone) return
  const app = robot.ui.application as
    | { behavior?: { launchMiniApp(id: string): boolean }; distribute?(event: string, ...values: unknown[]): void }
    | undefined
  const style = new Style({ font: 'k8x12-12' })
  const captions = new RollingTextLines({
    rows: 3,
    width: UI.screenWidth - 72,
    measure: (character) => style.measure(character).width ?? 0,
  })
  const captionOptions =
    UI.faceViewport.height > UI.screenHeight ? { bottom: -UI.space, paddingY: UI.space / 2 } : undefined
  let phase: MuseConversationState['phase'] = 'idle'
  let pairingView: ((state: MuseConversationState) => void) | undefined
  let pairingCleanup: Promise<void> | undefined
  let conversationStart: Promise<void> | undefined
  let closed = false
  let talking = false
  let drawerLabel: string | undefined
  let drawerAction: Disposable | undefined
  let unregister: (() => void) | undefined

  let mouthTimer: ReturnType<typeof Timer.repeat> | undefined
  let mouthOpen = false

  function toggleMouth() {
    mouthOpen = !mouthOpen
    robot.face.setMouthOpen(mouthOpen ? 1 : 0, true)
  }

  function stopMouth() {
    if (mouthTimer !== undefined) Timer.clear(mouthTimer)
    mouthTimer = undefined
    if (mouthOpen) toggleMouth()
  }

  function atRest() {
    return idleStates.some((idle) => idle === phase)
  }

  function reportError() {
    if (closed) return
    robot.log.warn('Muse action failed')
    robot.ui.showBalloon(localize('muse.failed'))
  }

  function setTalking(pressed: boolean) {
    if (closed || (pressed ? !['ready', 'thinking', 'speaking'].includes(phase) || talking : !talking)) return
    talking = pressed
    void control.setTalking(pressed).catch(reportError)
  }

  function drawCaption(text: string) {
    robot.ui.showBalloonLines?.(captions.append(text), captionOptions)
  }

  const control = provider.createMuseConversationControl({
    realtime: true,
    microphone,
    speaker: robot.audio.speaker,
    volume: robot.audio.volume ?? 1,
    onEvent(event) {
      if (closed) return
      switch (event.type) {
        case 'error':
          if (!event.fatal) {
            talking = false
            stopMouth()
            robot.ui.showBalloon(localize('muse.retryTurn'))
          }
          break
        case 'input.level':
          app?.distribute?.('onChatInputLevel', event.value * 32768)
          break
        case 'output.level':
          if (phase !== 'speaking') break
          if (event.value === 0) stopMouth()
          else if (mouthTimer === undefined) {
            // Binary mouth sprites need a full opening even during quiet speech.
            toggleMouth()
            mouthTimer = Timer.repeat(toggleMouth, 250)
          }
          break
        case 'input.transcript':
          if (event.value.final && event.value.text) {
            captions.clear()
            drawCaption(event.value.text)
          }
          break
        case 'turn.started':
          captions.clear()
          break
        case 'output.text':
          drawCaption(event.delta)
          break
        case 'turn.ended':
          stopMouth()
          break
      }
    },
    onState(state) {
      if (closed) return
      if (pairingView) return pairingView(state)
      const previous = phase
      phase = state.phase
      if (phase !== 'speaking') stopMouth()
      const active = phase === 'ready' || phase === 'listening' || phase === 'thinking' || phase === 'speaking'
      if (active && previous === 'connecting') {
        app?.distribute?.('onPushToTalk', setTalking)
        robot.ui.hideBalloon()
      }
      if (!active || (previous === 'listening' && phase !== 'listening')) talking = false
      if (!active) {
        app?.distribute?.('onPushToTalk', undefined)
      }
      app?.distribute?.('onChatState', statusBarStates[phase] ?? ChatStatusBarState.DISCONNECTED)
      updateDrawer()
      switch (phase) {
        case 'connecting':
          robot.ui.showBalloon(localize('muse.connecting'))
          break
        case 'idle':
          robot.ui.hideBalloon()
          break
        case 'unpaired':
          robot.ui.showBalloon(localize(state.sdkReady ? 'muse.pairRequired' : 'muse.sdkTokenRequired'))
          break
        case 'failed':
          robot.ui.showBalloon(
            localize(state.error === 'gemini_key_missing' ? 'muse.geminiTokenRequired' : 'muse.failed'),
          )
          break
      }
    },
  })

  async function startConversation() {
    if (closed || !atRest() || conversationStart || pairingView || pairingCleanup) return
    conversationStart = Promise.resolve().then(async () => {
      const network = await robot.connectivity.network?.ready
      if (closed || !atRest() || pairingView || pairingCleanup) return
      if (network?.status !== 'connected') {
        robot.ui.showBalloon(localize('muse.wifiRequired'))
        return
      }
      await control.start()
    })
    try {
      await conversationStart
    } finally {
      conversationStart = undefined
    }
  }

  function openPairing() {
    if (closed || pairingView) return
    if (!app?.behavior?.launchMiniApp(appId)) reportError()
  }

  function updateDrawer() {
    if (closed) return
    let label = 'muse.end'
    if (atRest()) {
      try {
        label = provider.isMusePaired() ? 'muse.start' : 'muse.pair'
      } catch {
        label = 'muse.pair'
        reportError()
      }
    }
    if (drawerLabel === label) return
    drawerAction?.[Symbol.dispose]()
    drawerLabel = label
    drawerAction = robot.ui.drawer.addDrawerButton({
      key: drawerKey,
      label: localize(label),
      callback: () => {
        if (closed) return
        robot.ui.closeDrawer()
        if (label === 'muse.pair') void Promise.resolve().then(openPairing).catch(reportError)
        else {
          const run = label === 'muse.start' ? startConversation() : control.end()
          void run.catch(reportError)
        }
      },
    })
  }

  function createPairing({ width, height, scope, close }: MiniAppContext) {
    let step: PairingStep = 'starting'
    let name = ''
    let disposed = false
    const screen = createPairingScreen(width, height, () => void advance().catch(fail), close)
    function show(next: PairingStep) {
      if (disposed) return
      step = next
      screen.render(step, name)
    }
    function fail() {
      if (step !== 'auth' && step !== 'storage' && step !== 'notify') show('failed')
    }
    async function advance() {
      if (disposed) return
      if (step === 'confirm') {
        show('receiving')
        if (!(await control.confirmPairing()) && control.snapshot().phase !== 'review') fail()
      } else if (step === 'review') {
        show('checking')
        const network = await robot.connectivity.network?.ready
        if (disposed || control.snapshot().phase !== 'review') return
        if (network?.status !== 'connected') return show('wifi')
        show('saving')
        if (await control.savePairing()) {
          show('done')
          updateDrawer()
        } else if (control.snapshot().phase !== 'failed') fail()
      }
    }
    show('starting')
    if (closed || !atRest() || conversationStart || pairingView || pairingCleanup) {
      show('busy')
      return screen.content
    }
    scope.own(() => {
      disposed = true
      pairingCleanup = control
        .cancelPairing()
        .catch(reportError)
        .finally(() => {
          pairingView = undefined
          pairingCleanup = undefined
          if (closed) return
          // Pairing has its own status display. Clear the previous call's state on return.
          phase = control.snapshot().phase
          app?.distribute?.('onChatState', ChatStatusBarState.DISCONNECTED)
          updateDrawer()
        })
    })
    pairingView = (state) => {
      if (disposed) return
      if (state.name) name = state.name
      switch (state.phase) {
        case 'pairing':
          if (step === 'starting') show('waiting')
          break
        case 'confirm':
        case 'review':
          show(state.phase)
          break
        case 'unpaired':
          show('sdk')
          break
        case 'failed':
          if (state.error === 'pairing_wifi_unavailable') return show('wifi')
          if (state.error === 'pairing_notify_failed') return show('notify')
          show(
            state.error === 'pairing_auth_failed'
              ? 'auth'
              : state.error === 'pairing_save_failed'
                ? 'storage'
                : 'failed',
          )
          break
      }
    }
    robot.ui.hideBalloon()
    void control
      .startPairing()
      .then((started) => {
        if (!started && step === 'starting') fail()
      })
      .catch(fail)
    return screen.content
  }

  robot.lifecycle.onClose(async () => {
    closed = true
    try {
      stopMouth()
      unregister?.()
      drawerAction?.[Symbol.dispose]()
      app?.distribute?.('onPushToTalk', undefined)
      app?.distribute?.('onChatState', ChatStatusBarState.DISCONNECTED)
      robot.ui.hideBalloon()
    } finally {
      await pairingCleanup
      await control.close()
    }
  })
  unregister = robot.ui.miniApps.register({ id: appId, title: localize('muse.pair'), create: createPairing }, null)
  trace('[Muse] pairing mini app registered\n')
  updateDrawer()
  robot.input.button?.a?.subscribe((event) => setTalking(event.pressed))
}
