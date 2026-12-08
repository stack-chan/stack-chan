import { createFindHubWorkflow, type FindHubViewState } from 'find-hub-workflow'
import { defineMod } from 'mod-kit'
import { Container, Label } from 'piu/MC'
import Time from 'time'
import Timer from 'timer'

const style = new Style({ font: 'k8x12-12', color: '#111111', horizontal: 'center', vertical: 'middle' })
const screenSkin = new Skin({ fill: '#ffffff' })
const buttonSkin = new Skin({ fill: '#dddddd' })

function actionLabel(
  text: string,
  layout: { left?: number; right?: number; width?: number; top: number; height: number },
  action: () => void,
  hold = 0,
): Label {
  return new Label(null, {
    ...layout,
    string: text,
    style,
    skin: buttonSkin,
    active: true,
    Behavior: class extends Behavior {
      touch: { id: number; ticks: number } | undefined

      onTouchBegan(label: Label, id: number, x: number, y: number, ticks: number) {
        if (this.touch) return
        this.touch = { id, ticks }
        label.captureTouch(id, x, y, ticks)
      }

      onTouchMoved(label: Label, id: number, x: number, y: number) {
        if (!label.hit(x, y)) this.onTouchCancelled(label, id)
      }

      onTouchCancelled(_label: Label, id: number) {
        if (this.touch?.id === id) this.touch = undefined
      }

      onTouchEnded(label: Label, id: number, x: number, y: number, ticks: number) {
        const touch = this.touch
        if (touch?.id !== id) return
        this.touch = undefined
        if (label.hit(x, y) && ticks - touch.ticks >= hold) action()
      }
    },
  })
}

export default defineMod({
  async setup(context) {
    const { ui, log } = context
    const findHub = context.connectivity.findHub
    if (!findHub) {
      log.warn('[find_hub] Find Hub capability is unavailable on this host')
      ui.showBalloon('Find Hub unavailable')
      return
    }

    let refreshScreen: ((view: FindHubViewState) => void) | undefined
    const startedAt = Time.ticks
    const workflow = createFindHubWorkflow({
      findHub,
      playLocalTone: (hz, duration) => context.audio.tone(hz, duration),
      now: () => Time.delta(startedAt),
      log,
      onViewChanged: (view) => refreshScreen?.(view),
    })
    context.lifecycle.onClose(() => {
      const result = workflow.close()
      if (result.ok === false) log.warn(`[find_hub] Close failed (${result.error.code})`)
    })

    const started = await workflow.start()
    if (started.ok === false) {
      if (!context.lifecycle.closed) {
        log.error(`[find_hub] Startup failed (${started.error.code})`)
        ui.showBalloon('Find Hub unavailable')
      }
      return
    }
    const view = started.value
    log.info(`[find_hub] ready id=${view.shortDeviceId} deviceId=${view.deviceId} state=${view.statusText}`)
    const balloon = ui.showBalloon(`Find Hub ${view.shortDeviceId}`)
    let balloonTimer: ReturnType<typeof Timer.set> | undefined = Timer.set(() => {
      balloonTimer = undefined
      balloon[Symbol.dispose]()
    }, 2500)
    context.lifecycle.onClose(() => {
      if (balloonTimer !== undefined) Timer.clear(balloonTimer)
    })

    let closeScreen: (() => void) | undefined
    ui.drawer.addDrawerButton({
      key: 'find-hub',
      label: 'Find Hub',
      callback() {
        if (closeScreen) return
        const status = new Label(null, { left: 8, right: 8, top: 35, height: 30, style })
        const radio = actionLabel('', { left: 8, right: 8, top: 66, height: 30 }, () => run(workflow.toggleRadio))
        let confirming = false
        const refresh = (current: FindHubViewState) => {
          confirming = current.identifyConfirming
          status.string = current.statusText
          radio.string = current.radioActive ? 'Disable radio' : 'Enable radio'
        }
        async function run(
          action: () => ReturnType<typeof workflow.toggleRadio> | ReturnType<typeof workflow.toggleSound>,
        ) {
          const result = await action()
          if (result.ok === false && refreshScreen === refresh) status.string = result.error.message
        }
        const screen = new Container(null, {
          left: 0,
          right: 0,
          top: 0,
          bottom: 0,
          skin: screenSkin,
          contents: [
            new Label(null, {
              left: 8,
              right: 76,
              top: 3,
              height: 30,
              style,
              string: `Find Hub (${view.shortDeviceId})`,
            }),
            actionLabel('Back', { right: 8, width: 64, top: 3, height: 30 }, () => closeScreen?.()),
            status,
            radio,
            actionLabel('Test / stop sound', { left: 8, right: 8, top: 101, height: 30 }, () =>
              run(workflow.toggleSound),
            ),
            actionLabel(
              'Hold 2s x2: identify',
              { left: 8, right: 8, top: 136, height: 30 },
              () => run(workflow.pressIdentify),
              2000,
            ),
            actionLabel(
              'Hold 3s: key recovery',
              { left: 8, right: 8, top: 171, height: 30 },
              () => run(workflow.pressKeyRecovery),
              3000,
            ),
            actionLabel(
              'Hold 5s: erase owner',
              { left: 8, right: 8, top: 206, height: 30 },
              () => run(workflow.pressEraseOwner),
              5000,
            ),
          ],
        })
        refreshScreen = refresh
        refresh(workflow.getViewState())
        const timer = Timer.repeat(() => {
          if (!confirming) return
          const current = workflow.getViewState()
          if (!current.identifyConfirming) refresh(current)
        }, 250)
        ui.closeDrawer()
        let closed = false
        const close = ui.setMain(screen, {
          onClose() {
            closed = true
            Timer.clear(timer)
            refreshScreen = undefined
            closeScreen = undefined
          },
        })
        if (!closed) closeScreen = close
      },
    })
  },
})
