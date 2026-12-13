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

export function openLiveMode(context, settings) {
  const drawer = context.ui.drawer
  const controls = []
  const addControl = (spec) => controls.push(drawer.addDrawerButton(spec))
  const networkReady = context.connectivity.network?.ready

  let session = null
  let active = false
  let starting = false
  let stopRequested = false
  let muted = false
  let disposed = false
  let releaseFailed = false
  let statusBalloon
  let releaseFacePause
  let lastMouthUpdate = -Infinity

  function showStatus(text) {
    statusBalloon = context.ui.showBalloon(text)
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
    if (!active) return
    if (event.type === 'output.level') {
      const now = Date.now()
      if (event.value !== 0 && now - lastMouthUpdate < 100) return
      lastMouthUpdate = event.value === 0 ? -Infinity : now
      setMouth(Math.min(10, Math.round((event.value * 32768) / 200)) / 10)
    } else if (event.type === 'error') {
      resetMouth()
      if (event.fatal) void stop()
    } else if (event.type === 'turn.ended') {
      resetMouth()
    }
  }

  async function start() {
    if (disposed || active || starting) return
    starting = true
    stopRequested = false
    try {
      if (typeof settings.apiKey !== 'string' || !settings.apiKey.trim()) {
        showStatus(messages.configuration)
        return
      }
      try {
        const ready = await networkReady
        if (disposed || stopRequested) return
        if (ready && ready.status !== 'connected') {
          showStatus('Sem rede')
          return
        }
      } catch {
        // Proceed without a network-ready signal; the worker reports its own failures.
      }
      if (disposed || stopRequested) return
      showStatus(messages.connecting)
      drawer.setDrawerButtonState(SESSION, true)

      const prepared = context.conversation.ChatConversation.create({
        provider: {
          type: 'googleGeminiLive',
          apiKey: settings.apiKey,
          modelID: settings.model,
          voiceID: settings.voice,
          instructions: settings.instructions,
        },
        microphoneMuted: false,
        onEvent: onSessionEvent,
      })
      if (prepared.ok === false) {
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
        return
      }
      if (!opened || opened.ok === false) {
        showStatus(messages.error)
        drawer.setDrawerButtonState(SESSION, false)
        return
      }
      session = opened.value
      active = true
      muted = false
      try {
        session.setVolume(settings.volume ?? 0.1)
      } catch {
        // Volume is optional; keep the default.
      }
      pauseFace()
      drawer.setDrawerButtonState(MUTE, muted)
      showStatus(messages.connected)
    } finally {
      starting = false
    }
  }

  async function stop() {
    stopRequested = true
    const s = session
    session = null
    if (!active) return
    active = false
    resetMouth()
    if (!disposed) showStatus(messages.closing)
    if (s) {
      try {
        const result = await s.close({ mode: 'abort' })
        if (result && result.ok === false) releaseFailed = true
      } catch {
        releaseFailed = true
      }
    }
    resumeFace()
    drawer.setDrawerButtonState(SESSION, false)
    drawer.setDrawerButtonState(MUTE, false)
    if (!disposed) showStatus(releaseFailed ? messages.error : messages.idle)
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
      void session.setMicrophoneMuted(next).then((result) => {
        if (disposed) return
        muted = result.ok ? next : muted
        drawer.setDrawerButtonState(MUTE, muted)
      })
    },
  })

  return async () => {
    disposed = true
    statusBalloon?.[Symbol.dispose]?.()
    for (const control of controls) control?.[Symbol.dispose]?.()
    await stop()
    if (releaseFailed) throw new Error('Conversation audio release unconfirmed')
  }
}
