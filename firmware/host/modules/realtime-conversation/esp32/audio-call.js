import { borrowLiveAudio, fullDuplexAudioRequirements } from 'realtimeConversation/audioLease'
import request from 'realtimeConversation/http'
import Transport from 'realtimeConversation/transport'
import { createVoiceScope, requireActive } from 'stackchan/voice/scope'
import { err, ok } from 'stackchan-result'
import Time from 'time'
import Timer from 'timer'

const callIdPattern = /^[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}$/
const validOrigin = /^https:\/\/[a-zA-Z0-9.-]+(?::[0-9]{1,5})?$/
const failure = (code, message) => err({ code, message })
const closed = () => failure('context-closed', 'Audio call is closed')
const log = (event, fields) => trace(`[phone-call] ${JSON.stringify({ event, ticks: Time.ticks, ...fields })}\n`)
const previewCapture = Object.freeze({ width: 96, height: 96, imageType: 'rgb565le' })

function waitForPreviewFrame(signal) {
  if (signal.aborted) return Promise.resolve()
  return new Promise((resolve) => {
    const cancel = () => {
      Timer.clear(timer)
      finish()
    }
    const finish = () => {
      signal.removeEventListener('abort', cancel)
      resolve()
    }
    const timer = Timer.set(finish, 2000)
    signal.addEventListener('abort', cancel)
  })
}

function notify(listener, value) {
  try {
    listener(value)
  } catch {
    log('subscriber-error')
  }
}

function emit(listeners, value) {
  for (const listener of [...listeners]) {
    if (listeners.has(listener)) notify(listener, value)
  }
}

function observe(listeners, listener, value, retain = true) {
  if (typeof listener !== 'function') return () => {}
  if (retain) listeners.add(listener)
  if (value !== undefined) notify(listener, value)
  return () => {
    listeners.delete(listener)
  }
}

export function createAudioCall({ microphone, speaker, motion, openPerformance, openCamera }) {
  let owner
  return {
    listen(options) {
      if (owner) return failure('connectivity-failed', 'An audio call listener is already open')
      const { origin, deviceToken, certificate } = options?.endpoint ?? {}
      if (
        typeof origin !== 'string' ||
        !validOrigin.test(origin) ||
        typeof deviceToken !== 'string' ||
        !/^[A-Za-z0-9_-]{32,}$/.test(deviceToken) ||
        (certificate !== undefined && typeof certificate !== 'string')
      )
        return failure('connectivity-failed', 'Invalid audio call endpoint')
      owner = openListener(
        { origin, deviceToken, certificate },
        { microphone, speaker, motion, openPerformance, openCamera },
        () => {
          owner = undefined
        },
      )
      return ok(owner)
    },
  }
}

function openListener(
  { origin, deviceToken, certificate },
  { microphone, speaker, motion, openPerformance, openCamera },
  release,
) {
  const incomingListeners = new Set()
  let current, pollTimer, pollTask, closing
  const active = (call) => !closing && current === call && !call.closing
  const post = async (path, body = {}) => {
    const response = await request(origin + path, {
      method: 'POST',
      headers: { Authorization: `Bearer ${deviceToken}`, 'Content-Type': 'application/json' },
      body: JSON.stringify(body),
      certificate: certificate || undefined,
      timeoutMs: 5000,
    })
    if (!response.ok) throw new Error('Audio call signaling request failed')
    return JSON.parse(await response.text())
  }
  const path = (call, action) => `/api/call/${call.id}/${action}`
  const snapshot = (call) => Object.freeze({ state: call.state, neckControl: call.neckControl })
  function updateSession(call, state, neckControl = call.neckControl) {
    if (call.state === state && call.neckControl === neckControl) return
    call.state = state
    call.neckControl = neckControl
    emit(call.stateListeners, snapshot(call))
  }

  function schedulePoll() {
    if (!closing && !pollTask && pollTimer === undefined && !current?.answerApplied) {
      pollTimer = Timer.set(() => {
        pollTimer = undefined
        poll()
      }, 1000)
    }
  }

  function clearWatchdog(call) {
    if (call.watchdog !== undefined) Timer.clear(call.watchdog)
    call.watchdog = undefined
  }

  function connected(call) {
    if (!active(call) || call.state !== 'connecting') return
    try {
      call.performance?.connected()
    } catch {
      log('qos-connected-error', { id: call.id })
    }
    updateSession(call, 'connected')
  }

  function releaseNeck(call) {
    if (!call.neck) return
    const neck = call.neck
    call.neck = undefined
    call.neckClose = Promise.resolve()
      .then(() => neck.close())
      .catch(() => failure('motion-failed', 'Could not release call motion'))
    return call.neckClose
  }

  function unbind(call) {
    try {
      call.peer?.unbindYaw?.()
    } catch {
      log('neck-unbind-error', { id: call.id })
    }
  }

  function sendCameraStatus(call, state) {
    if (!active(call) || call.controlLost) return
    try {
      call.peer.send(JSON.stringify({ type: 'camera-status', callId: call.id, state }))
    } catch {
      log('camera-status-error', { id: call.id })
    }
  }

  function clearPreviewFrame(call) {
    try {
      call.peer.clearCameraFrame()
    } catch {
      log('camera-clear-error', { id: call.id })
    }
  }

  function stopPreview(call) {
    const preview = call.preview
    if (!preview) return call.previewClosing
    call.preview = undefined
    preview.scope.abort()
    clearPreviewFrame(call)
    call.previewClosing = preview.done
    return call.previewClosing
  }

  function setPreview(call, enabled) {
    if (!enabled) {
      void Promise.resolve(stopPreview(call)).then((released) => {
        if (!call.preview) sendCameraStatus(call, released === false ? 'unavailable' : 'off')
      })
      return
    }
    if (
      !call.cameraAllowed ||
      !openCamera ||
      call.controlLost ||
      !call.peer.offerCameraFrame ||
      !call.peer.clearCameraFrame
    ) {
      sendCameraStatus(call, 'unavailable')
      return
    }
    if (call.preview) return

    const previous = call.previewClosing
    const preview = { scope: createVoiceScope(call.scope.signal), done: undefined }
    call.preview = preview
    const { signal } = preview.scope
    let released = true
    preview.done = (async () => {
      if ((await previous) === false) {
        released = false
        return
      }
      if (signal.aborted) return
      const opened = await openCamera(previewCapture, signal)
      if (!opened.ok && signal.aborted) return
      if (!opened.ok) throw new Error(opened.error.message)
      const camera = opened.value
      try {
        if (!signal.aborted) sendCameraStatus(call, 'on')
        while (!signal.aborted) {
          const captured = await camera.capture(previewCapture)
          if (!captured.ok && signal.aborted) break
          if (!captured.ok) throw new Error(captured.error.code)
          const frame = captured.value
          if (frame) {
            try {
              if (signal.aborted) break
              if (
                frame.width !== previewCapture.width ||
                frame.height !== previewCapture.height ||
                frame.imageType !== previewCapture.imageType ||
                frame.buffer.byteLength !== previewCapture.width * previewCapture.height * 2
              )
                throw new Error('camera-format')
              call.peer.offerCameraFrame(frame.buffer)
            } finally {
              frame[Symbol.dispose]()
            }
          }
          await waitForPreviewFrame(signal)
        }
      } finally {
        try {
          released = (await camera.close()).ok
        } catch {
          released = false
        }
        if (!released) log('camera-release-error', { id: call.id })
      }
    })()
      .catch((error) => {
        if (!signal.aborted) log('camera-preview-error', { id: call.id, reason: error.message })
      })
      .then(() => {
        preview.scope.dispose()
        if (call.preview === preview) {
          call.preview = undefined
          call.previewClosing = preview.done
          clearPreviewFrame(call)
          sendCameraStatus(call, 'unavailable')
        }
        return released
      })
  }

  function loseControl(call, reason) {
    if (!active(call) || call.controlLost) return
    call.controlLost = true
    unbind(call)
    void stopPreview(call)
    void releaseNeck(call)
    if (call.neckControl === 'active') updateSession(call, call.state, 'unavailable')
    log('neck-disabled', { id: call.id, reason })
    clearWatchdog(call)
    let previous = renderedSamples(call)
    let misses = 0
    async function check() {
      let state
      try {
        state = (await post(path(call, 'media-status'))).state
      } catch {}
      if (!active(call)) return
      const samples = renderedSamples(call)
      misses = samples === previous && state !== 'active' ? misses + 1 : 0
      previous = samples
      if (state === 'ended' || misses >= 4) {
        void closeCall(call, true, state === 'ended' ? 'caller-end' : 'peer-timeout')
        return
      }
      if (samples > 0) connected(call)
      if (active(call)) call.watchdog = Timer.set(check, 2500)
    }
    if (active(call)) call.watchdog = Timer.set(check, 2500)
  }

  function renderedSamples(call) {
    try {
      return call.peer?.stats.renderedSamples ?? 0
    } catch {
      return 0
    }
  }

  function watchPeer(call) {
    if (call.controlLost) return
    clearWatchdog(call)
    call.watchdog = Timer.set(() => loseControl(call, 'ping-timeout'), 10000)
  }

  function closeCall(call, notifyPeer, reason) {
    if (call.closing) return call.closing
    call.closing = Promise.resolve().then(async () => {
      await call.starting?.catch(() => {})
      let failed = false
      try {
        await call.peer?.close()
        if (call.peer) log('audio', call.peer.stats)
      } catch {
        failed = true
      }
      try {
        await call.audio?.close()
      } catch {
        failed = true
      }
      try {
        const released = await (releaseNeck(call) ?? call.neckClose)
        if (released?.ok === false) failed = true
      } catch {
        failed = true
      }
      if ((await call.previewClosing) === false) failed = true
      try {
        call.performance?.close()
      } catch {
        failed = true
      }
      if (notifyPeer) {
        try {
          await post(path(call, 'end'))
        } catch {
          log('end-notify-failed', { id: call.id })
        }
      }
      if (current === call) current = undefined
      schedulePoll()
      return failed ? failure('lifecycle-failed', 'Could not close audio call resources') : ok(undefined)
    })
    clearWatchdog(call)
    unbind(call)
    void stopPreview(call)
    call.scope.abort()
    if (call.audio)
      void Promise.resolve()
        .then(() => call.audio.setInputEnabled(false))
        .catch(() => {})
    log('end', { id: call.id, reason })
    call.incomingState = 'closed'
    updateSession(call, 'closed', call.neckControl === 'active' ? 'unavailable' : call.neckControl)
    emit(call.incomingStateListeners, 'closed')
    call.incomingStateListeners.clear()
    call.stateListeners.clear()
    call.levelListeners.clear()
    return call.closing
  }

  function handle(call, event) {
    if (!active(call)) return
    if (event.type === 'offer') {
      void post(path(call, 'offer'), { sdp: event.sdp }).catch(() => closeCall(call, true, 'offer-post'))
    } else if (event.type === 'message') {
      if (!call.answerApplied || typeof event.data !== 'string' || event.data.length > 256) return
      let msg
      try {
        msg = JSON.parse(event.data)
      } catch {
        return
      }
      if (msg?.callId !== call.id) return
      if (msg.type === 'ping') {
        try {
          watchPeer(call)
          call.peer.send(JSON.stringify({ type: 'pong', callId: call.id }))
          if (call.state === 'connecting') log('first-ping', { id: call.id })
          connected(call)
        } catch {
          loseControl(call, 'pong-send')
        }
      } else if (msg.type === 'camera' && typeof msg.enabled === 'boolean') setPreview(call, msg.enabled)
      else if (msg.type === 'end') void closeCall(call, true, 'caller-end')
    } else if (event.type === 'control-disconnected') loseControl(call, 'control-disconnected')
    else if (event.type === 'disconnected') void closeCall(call, true, 'peer-disconnected')
    else if (event.type === 'error') {
      log('peer-error', { id: call.id, stage: event.stage, code: event.code })
      void closeCall(call, true, 'transport-error')
    }
  }

  async function prepareNeck(call, requested) {
    if (!requested || !call.peerAllowsNeck || typeof motion?.acquireTorque !== 'function') return false
    try {
      const acquired = await motion.acquireTorque('yaw-pwm')
      if (!acquired.ok) return false
      call.neck = acquired.value
      requireActive(call.scope.signal)
      const ready = await call.neck.prepareYawPWM?.()
      if (ready?.ok) return true
    } catch {
      log('neck-prepare-error', { id: call.id })
    }
    await releaseNeck(call)
    return false
  }

  async function start(call, neckControl) {
    requireActive(call.scope.signal)
    call.stage = 'performance'
    call.performance = openPerformance?.()
    call.stage = 'signaling-accept'
    await post(path(call, 'accept'))
    requireActive(call.scope.signal)
    log('local-answer', { id: call.id })
    call.stage = 'neck-prepare'
    const neckReady = await prepareNeck(call, neckControl)
    requireActive(call.scope.signal)
    call.stage = 'audio-acquire'
    call.audio = await microphone.runtime.acquire(microphone, speaker, fullDuplexAudioRequirements, {
      budget: { maxBufferedBytes: 131072, maxBufferedMs: 1000 },
      signal: call.scope.signal,
      onLevel({ direction, value }) {
        if (direction === 'output' && call.answerApplied && active(call)) emit(call.levelListeners, value)
      },
    })
    requireActive(call.scope.signal)
    await call.audio.setInputEnabled(false)
    requireActive(call.scope.signal)
    call.audio.setVolume(0.1)
    call.stage = 'transport-create'
    call.peer = new Transport((event) => handle(call, event), borrowLiveAudio(call.audio.input, call.audio.output))
    let bound = false
    if (neckReady) {
      try {
        bound = call.peer.bindYaw?.(call.id) === true
      } catch {
        log('neck-bind-error', { id: call.id })
      }
      if (!bound) {
        unbind(call)
        await releaseNeck(call)
      }
    }
    requireActive(call.scope.signal)
    updateSession(call, 'connecting', bound ? 'active' : neckControl ? 'unavailable' : 'disabled')
    requireActive(call.scope.signal)
    log('neck-prepared', { id: call.id, ready: bound })
    call.stage = 'transport-start'
    call.peer.start({ audioWithoutControl: true })
  }

  function incomingCall(id, peerAllowsNeck) {
    const call = {
      id,
      peerAllowsNeck,
      scope: createVoiceScope(),
      incomingState: 'ringing',
      state: 'connecting',
      neckControl: 'disabled',
      muted: false,
      incomingStateListeners: new Set(),
      stateListeners: new Set(),
      levelListeners: new Set(),
    }
    const session = {
      id,
      subscribeState(listener) {
        return observe(call.stateListeners, listener, snapshot(call), active(call))
      },
      subscribePlaybackLevel(listener) {
        return observe(call.levelListeners, listener, undefined, active(call))
      },
      async setMuted(muted) {
        if (!active(call)) return closed()
        if (typeof muted !== 'boolean') return failure('audio-failed', 'Mute requires a boolean')
        call.muted = muted
        try {
          if (call.answerApplied) await call.audio.setInputEnabled(!muted)
          return active(call) ? ok(undefined) : closed()
        } catch {
          return failure('audio-failed', 'Could not change audio call mute state')
        }
      },
      close: () => closeCall(call, true, 'local-end'),
    }
    call.incoming = {
      id,
      ...(openCamera && { cameraAvailable: true }),
      subscribeState(listener) {
        return observe(call.incomingStateListeners, listener, call.incomingState, active(call))
      },
      async accept(options) {
        if (!active(call)) return closed()
        if (call.incomingState !== 'ringing')
          return failure('connectivity-failed', 'The audio call was already answered')
        const neckControl = options?.neckControl
        if (typeof neckControl !== 'boolean')
          return failure('connectivity-failed', 'Audio call acceptance requires an explicit neck control choice')
        if (options.camera !== undefined && typeof options.camera !== 'boolean')
          return failure('connectivity-failed', 'Camera permission must be a boolean')
        call.cameraAllowed = options.camera === true
        call.incomingState = 'accepting'
        call.starting = Promise.resolve().then(() => start(call, neckControl))
        emit(call.incomingStateListeners, 'accepting')
        try {
          await call.starting
          return active(call) ? ok(session) : closed()
        } catch (error) {
          if (!active(call)) return closed()
          log('start-error', { id: call.id, stage: call.stage })
          await closeCall(call, true, 'start')
          return failure(
            error?.code === 'device_busy' ? 'audio-busy' : 'connectivity-failed',
            'Could not start audio call',
          )
        }
      },
    }
    current = call
    emit(incomingListeners, call.incoming)
  }

  function poll() {
    if (closing || pollTask || current?.answerApplied) return
    const before = current
    pollTask = (async () => {
      try {
        const state = await post('/api/poll')
        if (closing || current !== before || before?.closing) return
        if (before && before.id !== state.id) await closeCall(before, false, 'signaling-ended')
        if (closing) return
        if (!current && state.state === 'ringing' && callIdPattern.test(state.id)) {
          incomingCall(state.id, state.neckControlAllowed === true)
        }
        if (current?.peer && current.id === state.id && state.state === 'answered' && !current.answerApplied) {
          if (typeof state.answer !== 'string' || !state.answer.startsWith('v=0')) throw new Error('Invalid SDP answer')
          const call = current
          call.peer.acceptAnswer(state.answer)
          call.answerApplied = true
          await call.audio.setInputEnabled(!call.muted)
          if (active(call)) {
            watchPeer(call)
            log('answer-sdp', { id: call.id })
          }
        }
      } catch {
        if (before && active(before)) await closeCall(before, true, 'poll-or-answer')
      } finally {
        pollTask = undefined
        schedulePoll()
      }
    })()
  }

  poll()
  return {
    subscribeIncoming(listener) {
      const call = current
      return observe(
        incomingListeners,
        listener,
        call?.incomingState === 'ringing' ? call.incoming : undefined,
        !closing,
      )
    },
    close() {
      if (closing) return closing
      closing = Promise.resolve().then(async () => {
        try {
          const result = current ? await closeCall(current, true, 'listener-close') : ok(undefined)
          await pollTask
          return result
        } finally {
          release()
        }
      })
      if (pollTimer !== undefined) Timer.clear(pollTimer)
      pollTimer = undefined
      incomingListeners.clear()
      if (current) void closeCall(current, true, 'listener-close')
      return closing
    },
  }
}
