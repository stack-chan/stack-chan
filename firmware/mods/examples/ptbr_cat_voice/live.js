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
  let releaseFacePause
  let lastMouthUpdate = -Infinity

  function showStatus(text) {
    statusBalloon?.[Symbol.dispose]?.()
    statusBalloon = context.ui.showBalloon(text)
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
      if (event.type === 'error') {
        trace(`[ptbr-voice] error during start code=${event.code} fatal=${event.fatal}\n`)
        if (event.fatal) fatalDuringStart = true
      }
      return
    }
    if (event.type === 'output.level') {
      const now = Date.now()
      if (event.value !== 0 && now - lastMouthUpdate < 100) return
      lastMouthUpdate = event.value === 0 ? -Infinity : now
      setMouth(Math.min(10, Math.round((event.value * 32768) / 200)) / 10)
    } else if (event.type === 'error') {
      trace(`[ptbr-voice] error code=${event.code} fatal=${event.fatal}\n`)
      resetMouth()
      if (event.fatal) void stop()
    } else if (event.type === 'turn.ended') {
      trace(`[ptbr-voice] turn.ended status=${event.status}\n`)
      resetMouth()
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
        trace('[ptbr-voice] missing api key\n')
        showStatus(messages.configuration)
        drawer.setDrawerButtonState(SESSION, false)
        return
      }
      trace(
        `[ptbr-voice] start keyLen=${settings.apiKey.trim().length} model=${settings.model} voice=${settings.voice}\n`,
      )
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
        microphoneMuted: false,
        onEvent: onSessionEvent,
      })
      if (prepared.ok === false) {
        trace(`[ptbr-voice] create failed code=${prepared.error?.code} message=${prepared.error?.message}\n`)
        releasePerformance()
        showStatus(messages.error)
        drawer.setDrawerButtonState(SESSION, false)
        return
      }
      let opened
      try {
        opened = await prepared.value.start()
      } catch (error) {
        trace(`[ptbr-voice] start threw ${String(error)}\n`)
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
        trace(
          `[ptbr-voice] open failed openedOk=${opened?.ok} code=${opened?.error?.code} message=${opened?.error?.message} fatalDuringStart=${fatalDuringStart}\n`,
        )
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
      trace('[ptbr-voice] connected\n')
      session = opened.value
      active = true
      muted = false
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
    } finally {
      starting = false
    }
  }

  async function stop() {
    trace(`[ptbr-voice] stop active=${active} starting=${starting}\n`)
    stopRequested = true
    if (closing) return closing
    const s = session
    session = null
    if (!active) {
      drawer.setDrawerButtonState(SESSION, false)
      drawer.setDrawerButtonState(MUTE, false)
      releasePerformance()
      return
    }
    active = false
    closing = (async () => {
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
    })()
    try {
      await closing
    } finally {
      closing = null
      releasePerformance()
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
        })
        .catch(() => {
          if (!disposed) drawer.setDrawerButtonState(MUTE, muted)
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
