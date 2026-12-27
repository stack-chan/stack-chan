import { defineMod } from 'mod-kit'

const DRAWER_KEY = 'dock-bridge:session'

function isSessionActive(state) {
  return state !== 'standby' && state !== 'blocked'
}

function errorMessage(error) {
  return error instanceof Error ? error.message : String(error)
}

export default defineMod({
  setup(context) {
    const drawer = context.ui?.drawer
    const remoteSession = context.conversation?.remoteSession
    let sessionActive = remoteSession ? isSessionActive(remoteSession.state) : false
    let activationError
    let ownsActivation = false
    let status
    const hideStatus = () => {
      status?.[Symbol.dispose]()
      status = undefined
    }
    const showStatus = (message) => {
      hideStatus()
      status = context.ui?.showBalloon(message)
    }
    context.lifecycle.onClose(() => {
      if (!ownsActivation) return
      const result = remoteSession.deactivate()
      if (!result.ok) throw new Error(result.error.message)
    })
    const setDrawerState = (active) => {
      sessionActive = active
      drawer?.setDrawerButtonState?.(DRAWER_KEY, active)
    }
    const activateSession = () => {
      if (!remoteSession) return false
      if (remoteSession.activationState === 'active') return true
      try {
        const activation = remoteSession.activate()
        if (!activation.ok) throw new Error(activation.error.message)
        ownsActivation = true
        activationError = undefined
        return true
      } catch (error) {
        activationError = errorMessage(error)
        context.log.info(`[dock-bridge] activation failed: ${activationError}`)
        return false
      }
    }
    const requestStart = () => {
      if (!remoteSession) {
        showStatus('USB会話未接続')
        context.log.info('[dock-bridge] cannot start: USB remote conversation capability is unavailable')
        return
      }
      if (!activateSession()) {
        setDrawerState(false)
        showStatus(`Codex有効化失敗\n${activationError ?? '不明なエラー'}`)
        return
      }
      try {
        const result = remoteSession.requestStart()
        if (!result.ok) throw new Error(result.error.message)
        const requestId = result.value
        setDrawerState(isSessionActive(remoteSession.state))
        hideStatus()
        context.log.info(`[dock-bridge] start request=${requestId}`)
        return requestId
      } catch (error) {
        setDrawerState(false)
        showStatus(`Codex開始失敗\n${errorMessage(error)}`)
        context.log.info(`[dock-bridge] start failed: ${errorMessage(error)}`)
      }
    }
    const requestStop = () => {
      if (!remoteSession) {
        showStatus('USB会話未接続')
        context.log.info('[dock-bridge] cannot stop: USB remote conversation capability is unavailable')
        return
      }
      try {
        const result = remoteSession.requestStop()
        if (!result.ok) throw new Error(result.error.message)
        const requestId = result.value
        setDrawerState(isSessionActive(remoteSession.state))
        hideStatus()
        context.log.info(`[dock-bridge] stop request=${requestId}`)
        return requestId
      } catch (error) {
        showStatus(`Codex停止失敗\n${errorMessage(error)}`)
        context.log.info(`[dock-bridge] stop failed: ${errorMessage(error)}`)
      }
    }

    if (drawer?.addDrawerButton) {
      drawer.addDrawerButton({
        key: DRAWER_KEY,
        label: 'Codex会話',
        kind: 'toggle',
        initialState: sessionActive,
        callback: () => {
          if (context.lifecycle.closed) return
          if (sessionActive) requestStop()
          else requestStart()
        },
      })
      context.log.info('[dock-bridge] drawer button registered')
    } else {
      context.log.info('[dock-bridge] drawer capability is unavailable')
    }

    if (!remoteSession) {
      context.log.info('[dock-bridge] USB remote conversation capability is unavailable')
      return
    }

    const activated = activateSession()

    remoteSession.subscribe((state, error) => {
      setDrawerState(isSessionActive(state))
      context.log.info(`[dock-bridge] state=${state}${error ? ` error=${error}` : ''}`)
    })
    remoteSession.subscribeTransport((state) => {
      context.log.info(`[dock-bridge] transport=${state}`)
    })

    const touchPanel = context.input.touchPanel
    if (!touchPanel) {
      context.log.info('[dock-bridge] top touch panel is unavailable; approval handling remains active')
      return
    }
    const handleTouch = (event) => {
      if (event.gesture === 'forwardSwipe') {
        requestStart()
      } else if (event.gesture === 'backwardSwipe') {
        requestStop()
      }
    }
    touchPanel.subscribe(handleTouch)
    context.log.info(
      `[dock-bridge] ready: activation=${activated ? 'active' : 'retry'}, transport=${remoteSession.transportState}, forward swipe starts, backward swipe stops`,
    )
  },
})
