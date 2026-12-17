import { Behavior, Container, Skin } from 'piu/MC'
import Timer from 'timer'

const STATUS_BALLOON_TIMEOUT_MS = 15000
// ChatStatusBarState values: user microphone active vs. idle/hidden.
const CHAT_STATUS_DISCONNECTED = 1
const CHAT_STATUS_USER_SPEAKING = 5
const CHAT_STATUS_WAITING = 7

const SESSION = 'gemini-live:session'
const MUTE = 'gemini-live:mute'

const messages = {
  idle: 'Conversa Gemini encerrada',
  connecting: 'Conectando ao Gemini...',
  connected: 'Conversa Gemini ativa',
  closing: 'Encerrando conversa...',
  configuration: 'Configure a chave da API do Gemini',
  error: 'Erro na conversa. Inicie novamente',
}

const overlaySkin = new Skin({ fill: 'transparent' })

class TapOverlayBehavior extends Behavior {
  onCreate(_content, onTap) {
    this.onTap = onTap
    this.touch = undefined
    this.startX = 0
    this.startY = 0
    this.moved = false
  }

  onTouchBegan(content, id, x, y, ticks) {
    if (this.touch !== undefined) return
    this.touch = id
    this.startX = x
    this.startY = y
    this.moved = false
    content.captureTouch(id, x, y, ticks)
  }

  onTouchMoved(_content, id, x, y) {
    if (this.touch !== id) return
    // Allow a little finger wobble so interrupt taps still count during replies.
    if (Math.abs(x - this.startX) + Math.abs(y - this.startY) > 40) this.moved = true
  }

  onTouchEnded(content, id, x, y) {
    if (this.touch !== id) return
    this.touch = undefined
    const tapped = !this.moved && content.hit(x, y)
    if (tapped && this.onTap?.()) return
    // Keep the host's tap-to-reveal AppBar behavior working.
    content.bubble('onFaceTouch')
  }

  onTouchCancelled(_content, id) {
    if (this.touch === id) this.touch = undefined
  }
}

function createTapOverlay(onTap) {
  return new Container(onTap, {
    name: 'ptbr-voice-touch',
    left: 0,
    right: 0,
    top: 0,
    bottom: 0,
    active: true,
    skin: overlaySkin,
    Behavior: TapOverlayBehavior,
  })
}

export function openLiveMode(context, settings) {
  const drawer = context.ui.drawer
  const controls = []
  const addControl = (spec) => controls.push(drawer.addDrawerButton(spec))

  let session = null
  let performance = null
  let active = false
  let starting = false
  let stopRequested = false
  let muted = false
  let disposed = false
  let releaseFailed = false
  let closing = null
  let fatalDuringStart = false
  let statusBalloon
  let balloonTimer
  let tapOverlay
  let releaseFacePause
  let lastMouthUpdate = -Infinity
  let responding = false
  let restarting = false
  let announcedState
  let lastInputLevel = 0
  let lastInputLevelAt = -Infinity
  let responseWatchdog

  function clearResponseWatchdog() {
    if (responseWatchdog === undefined) return
    Timer.clear(responseWatchdog)
    responseWatchdog = undefined
  }

  // Half-duplex Chat leaves the mic muted until playback finishes. If I2S stalls
  // mid-reply, poke a restart so the session is not stuck "listening" forever.
  function pokeResponseWatchdog() {
    clearResponseWatchdog()
    if (!active || !responding || disposed) return
    responseWatchdog = Timer.set(() => {
      responseWatchdog = undefined
      if (!disposed && active && responding) void interruptReply()
    }, 2500)
  }

  function distribute(event, value) {
    try {
      const application = context.ui.application
      if (application && typeof application.distribute === 'function') application.distribute(event, value)
    } catch {
      // The microphone status indicator is optional UI.
    }
  }

  function hideStatus() {
    if (balloonTimer !== undefined) {
      Timer.clear(balloonTimer)
      balloonTimer = undefined
    }
    statusBalloon?.[Symbol.dispose]?.()
    statusBalloon = undefined
  }

  function showStatus(text) {
    hideStatus()
    statusBalloon = context.ui.showBalloon(text)
    balloonTimer = Timer.set(() => {
      balloonTimer = undefined
      statusBalloon?.[Symbol.dispose]?.()
      statusBalloon = undefined
    }, STATUS_BALLOON_TIMEOUT_MS)
  }

  function updateInputIndicator() {
    const listening = active && !muted && !responding
    const next = listening ? CHAT_STATUS_USER_SPEAKING : active ? CHAT_STATUS_WAITING : CHAT_STATUS_DISCONNECTED
    if (next !== announcedState) {
      announcedState = next
      distribute('onChatState', next)
    }
    if (!listening && lastInputLevel !== 0) {
      lastInputLevel = 0
      distribute('onChatInputLevel', 0)
    }
  }

  function addTapOverlay() {
    if (tapOverlay || disposed) return
    try {
      tapOverlay = createTapOverlay(() => {
        if (disposed || !active || !responding || restarting) return false
        void interruptReply()
        return true
      })
      context.ui.addEffect(tapOverlay, 'ptbr-voice-touch')
    } catch {
      tapOverlay = undefined
    }
  }

  function removeTapOverlay() {
    const overlay = tapOverlay
    tapOverlay = undefined
    if (!overlay) return
    try {
      overlay.active = false
      context.ui.removeEffect(overlay)
    } catch {
      // Best-effort cleanup.
    }
  }

  async function interruptReply() {
    if (disposed || !active || !responding || restarting) return
    restarting = true
    try {
      await stop()
      // A failed release must not open a second session on the same lease.
      if (!disposed && !releaseFailed) await start()
    } catch {
      // Restart is best effort; stop() reports its own status.
    } finally {
      restarting = false
      if (!disposed && !active) {
        drawer.setDrawerButtonState(SESSION, false)
        drawer.setDrawerButtonState(MUTE, false)
      }
    }
  }

  function releasePerformance() {
    const current = performance
    performance = null
    try {
      current?.close?.()
    } catch {
      // Releasing the low-latency lease is best effort.
    }
  }

  function setMouth(value) {
    try {
      context.face.setMouthOpen(value, true)
    } catch {
      // A rendering failure must not prevent session cleanup.
    }
  }

  function resetMouth() {
    lastMouthUpdate = -Infinity
    setMouth(0)
  }

  function pauseFace() {
    if (!releaseFacePause) {
      try {
        releaseFacePause = context.ui.pauseFaceMotion?.()
      } catch {
        releaseFacePause = undefined
      }
    }
  }

  function resumeFace() {
    if (releaseFacePause) {
      const resume = releaseFacePause
      releaseFacePause = undefined
      try {
        resume()
      } catch {
        // Optional face controls must not prevent session cleanup.
      }
    }
  }

  function onSessionEvent(event) {
    if (!active) {
      if (event.type === 'error' && event.fatal) fatalDuringStart = true
      return
    }
    if (event.type === 'output.level') {
      const now = Date.now()
      if (event.value !== 0 && now - lastMouthUpdate < 100) return
      lastMouthUpdate = event.value === 0 ? -Infinity : now
      setMouth(Math.min(10, Math.round((event.value * 32768) / 200)) / 10)
      if (event.value > 0) {
        if (!responding) {
          responding = true
          updateInputIndicator()
        }
        pokeResponseWatchdog()
      }
    } else if (event.type === 'turn.started') {
      // Do not hide the mic on turn.started alone — Gemini can signal a turn
      // before any PCM arrives; waiting for output.level keeps the indicator honest.
      pokeResponseWatchdog()
    } else if (event.type === 'input.level') {
      if (!active || muted || responding) return
      const now = Date.now()
      if (event.value > 0 && now - lastInputLevelAt < 100) return
      lastInputLevelAt = now
      const level = Math.max(0, Math.min(2000, Math.round(event.value * 2000)))
      if (level === lastInputLevel) return
      lastInputLevel = level
      distribute('onChatInputLevel', level)
    } else if (event.type === 'error') {
      responding = false
      clearResponseWatchdog()
      resetMouth()
      updateInputIndicator()
      if (event.fatal) void stop()
    } else if (event.type === 'turn.ended') {
      responding = false
      clearResponseWatchdog()
      resetMouth()
      updateInputIndicator()
    }
  }

  async function start() {
    if (disposed || active || starting) return
    if (closing) await closing
    if (disposed || active || starting) return
    starting = true
    stopRequested = false
    releaseFailed = false
    fatalDuringStart = false
    try {
      if (typeof settings.apiKey !== 'string' || !settings.apiKey.trim()) {
        showStatus(messages.configuration)
        drawer.setDrawerButtonState(SESSION, false)
        return
      }
      try {
        const ready = await context.connectivity.network?.ready
        if (disposed || stopRequested) {
          drawer.setDrawerButtonState(SESSION, false)
          return
        }
        if (ready && ready.status !== 'connected') {
          showStatus('Sem rede')
          drawer.setDrawerButtonState(SESSION, false)
          return
        }
      } catch {
        // Proceed without a network-ready signal; the worker reports its own failures.
      }
      if (disposed || stopRequested) {
        drawer.setDrawerButtonState(SESSION, false)
        return
      }
      showStatus(messages.connecting)
      drawer.setDrawerButtonState(SESSION, true)
      try {
        performance = context.conversation.openRealtimePerformance?.() ?? null
      } catch {
        performance = null
      }

      const prepared = context.conversation.ChatConversation.create({
        provider: {
          type: 'googleGeminiLive',
          apiKey: settings.apiKey,
          modelID: settings.model,
          voiceID: settings.voice,
          instructions: settings.instructions,
        },
        // Extra Chat PCM budget so Wi‑Fi jitter has room before the speaker ring.
        mediaBudget: { maxBufferedBytes: 192 * 1024, maxBufferedMs: 4000 },
        microphoneMuted: false,
        onEvent: onSessionEvent,
      })
      if (prepared.ok === false) {
        releasePerformance()
        showStatus(messages.error)
        drawer.setDrawerButtonState(SESSION, false)
        return
      }
      let opened
      try {
        opened = await prepared.value.start()
      } catch {
        opened = undefined
      }
      if (disposed || stopRequested) {
        if (opened?.ok) {
          try {
            await opened.value.close({ mode: 'abort' })
          } catch {
            // Ignore; the host already owns the lease on disposal.
          }
        }
        drawer.setDrawerButtonState(SESSION, false)
        releasePerformance()
        return
      }
      if (!opened || opened.ok === false || fatalDuringStart) {
        if (opened?.ok) {
          try {
            await opened.value.close({ mode: 'abort' })
          } catch {
            // The session already failed; nothing else to release.
          }
        }
        showStatus(messages.error)
        drawer.setDrawerButtonState(SESSION, false)
        releasePerformance()
        return
      }
      session = opened.value
      active = true
      muted = false
      responding = false
      lastInputLevel = 0
      try {
        session.setVolume(settings.volume ?? 0.1)
      } catch {
        // Volume is optional; keep the default.
      }
      try {
        performance?.connected?.()
      } catch {
        // The low-latency lease stays in connecting mode; the session still works.
      }
      pauseFace()
      drawer.setDrawerButtonState(MUTE, muted)
      showStatus(messages.connected)
      addTapOverlay()
      updateInputIndicator()
    } finally {
      starting = false
    }
  }

  async function stop() {
    stopRequested = true
    if (closing) return closing
    const s = session
    session = null
    if (!active) {
      responding = false
      removeTapOverlay()
      updateInputIndicator()
      drawer.setDrawerButtonState(SESSION, false)
      drawer.setDrawerButtonState(MUTE, false)
      releasePerformance()
      return
    }
    active = false
    responding = false
    clearResponseWatchdog()
    removeTapOverlay()
    updateInputIndicator()
    closing = (async () => {
      resetMouth()
      // A tap restarts the same conversation. Skip the "ended" balloon and
      // leave the session toggle on until start() finishes or fails.
      const reconnecting = restarting && !disposed
      if (!reconnecting) showStatus(messages.closing)
      if (s) {
        try {
          const result = await s.close({ mode: 'abort' })
          if (result && result.ok === false) releaseFailed = true
        } catch {
          releaseFailed = true
        }
      }
      resumeFace()
      const keepSessionButton = reconnecting && !releaseFailed
      if (!keepSessionButton) drawer.setDrawerButtonState(SESSION, false)
      drawer.setDrawerButtonState(MUTE, false)
      if (!disposed && !keepSessionButton) showStatus(releaseFailed ? messages.error : messages.idle)
    })()
    try {
      await closing
    } finally {
      closing = null
      releasePerformance()
      // Realtime UI lease can leave Piu's screen timer stopped; kick it so the
      // drawer/face respond again without requiring a reboot.
      try {
        globalThis.screen?.start?.(16)
      } catch {
        // Optional; the host scheduler may already be running.
      }
    }
  }

  addControl({
    key: SESSION,
    label: 'Conversa Gemini',
    kind: 'toggle',
    initialState: false,
    callback: () => {
      if (disposed) return
      if (active || starting) void stop()
      else void start()
    },
  })
  addControl({
    key: MUTE,
    label: 'Silenciar microfone',
    kind: 'toggle',
    initialState: false,
    callback: () => {
      if (disposed) return
      if (!active || !session) {
        drawer.setDrawerButtonState(MUTE, false)
        return
      }
      const next = !muted
      void session
        .setMicrophoneMuted(next)
        .then((result) => {
          if (disposed) return
          muted = result.ok ? next : muted
          drawer.setDrawerButtonState(MUTE, muted)
          updateInputIndicator()
        })
        .catch(() => {
          if (!disposed) drawer.setDrawerButtonState(MUTE, muted)
        })
    },
  })

  return async () => {
    disposed = true
    hideStatus()
    for (const control of controls) control?.[Symbol.dispose]?.()
    await stop()
    removeTapOverlay()
    updateInputIndicator()
    if (releaseFailed) throw new Error('Conversation audio release unconfirmed')
  }
}
