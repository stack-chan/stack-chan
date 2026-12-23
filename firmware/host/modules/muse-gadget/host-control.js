import { createHostMuseConversation } from 'muse-host-session'
import { createLiveAccount, createMuseLive } from 'muse-live'
import { networkReady } from 'muse-pairing/network'
import { createPairingPeripheral } from 'muse-pairing/peripheral'
import PairingNative, { AccountSession } from 'muse-pairing-native'
import { createPairingController } from 'muse-setup/pairing-controller'
import metadata from 'muse-setup-metadata'
import Preference from 'preference'
import { createConversationPipeline } from 'stackchan/voice/pipeline'
import { createVoiceScope } from 'stackchan/voice/scope'
import Time from 'time'

export function isMusePaired() {
  return metadata().setupComplete === true
}

export function createMuseConversationControl({ realtime = false, microphone, speaker, volume, onEvent, onState }) {
  let active
  let pairing
  let closing
  let shutdown
  const recovery = {}
  let state = { phase: 'idle' }

  function update(phase, extra) {
    state = { phase, ...extra }
    try {
      onState?.(state)
    } catch {}
  }

  function diagnostic(phase, values = []) {
    trace(`MUSE_HOST ${Time.ticks} ${phase} ${values.join(' ')}\n`)
  }

  function checkIdle() {
    if (shutdown || active || pairing || closing) throw new Error('Muse conversation busy')
  }

  function end() {
    if (closing) return closing
    const session = active
    if (!session) return Promise.resolve()
    active = undefined
    update('ending')
    closing = Promise.resolve().then(async () => {
      try {
        session.scope.abort()
        await session.pipeline?.close({ mode: 'abort', timeoutMs: 10000 })
        if (realtime && session.pipeline) diagnostic('audio_released')
      } finally {
        await session.remote
        await session.account?.close()
        session.scope.dispose()
        closing = undefined
        update(session.error ? 'failed' : 'idle', { error: session.error })
      }
    })
    return closing
  }

  async function start() {
    checkIdle()
    const identity = metadata()
    if (!identity.setupComplete) {
      update('unpaired', { sdkReady: identity.sdkReady })
      return false
    }
    const apiKey = realtime ? undefined : Preference.get('ai', 'geminiToken')
    if (!realtime && (typeof apiKey !== 'string' || !apiKey.trim())) {
      update('failed', { error: 'gemini_key_missing' })
      return false
    }
    const scope = createVoiceScope()
    const session = { account: undefined, scope, pipeline: undefined, error: undefined }
    active = session
    update('connecting')
    try {
      const account = realtime ? createLiveAccount(recovery) : AccountSession.restore()
      session.account = account
      const result = await account.connectApproved(account.generation)
      if (active !== session) return false
      if (result?.prepared !== true) throw new Error('Muse account unavailable')
      session.pipeline = createConversationPipeline({
        microphone,
        speaker,
        conversation: realtime
          ? createMuseLive(account, identity.deviceId, diagnostic, (done) => {
              session.remote = done
            })
          : createHostMuseConversation(account, identity.nodeId, apiKey.trim(), diagnostic),
        microphoneMuted: true,
        mediaBudget: realtime ? { maxBufferedBytes: 49152, maxBufferedMs: 1000 } : undefined,
        onEvent(event) {
          if (active !== session) return
          if (event.type === 'turn.started') {
            if (realtime) session.turnId = event.turnId
            if (!realtime || state.phase === 'ready') update('thinking')
          } else if (event.type === 'output.level' && event.value > 0 && state.phase === 'thinking') {
            diagnostic('first_pcm_level')
            update('speaking')
          } else if (
            (event.type === 'turn.ended' &&
              (!realtime ||
                (event.status !== 'interrupted' && state.phase !== 'listening' && event.turnId === session.turnId))) ||
            (event.type === 'input.transcript' && event.value.final && !event.value.text.trim())
          )
            update('ready')
          if (event.type === 'error') {
            diagnostic('error', [event.code])
            if (event.fatal) {
              session.error = event.code
              void end().catch(() => {})
            } else update('ready')
          }
          if (realtime && event.type === 'output.playback') diagnostic('playback_' + event.receipt.state)
          onEvent?.(event)
        },
      })
      session.pipeline.setVolume(volume)
      await session.pipeline.start(scope)
      if (active !== session) return false
      update('ready')
      return true
    } catch {
      if (active !== session) return false
      session.error = 'connection_failed'
      diagnostic(session.error)
      await end()
      return false
    }
  }

  function stopPairing() {
    const setup = pairing
    if (!setup) return Promise.resolve()
    setup.stopping ??= Promise.resolve()
      .then(() => setup.controller.close())
      .catch(() => diagnostic('pairing_close_failed'))
      .finally(() => {
        if (pairing === setup) pairing = undefined
      })
    return setup.stopping
  }

  function failPairing(setup, error) {
    if (pairing !== setup) return
    const alreadyStopping = setup.stopping
    const stopping = alreadyStopping ?? stopPairing()
    if (!alreadyStopping) update('failed', { error })
    return stopping
  }

  return {
    snapshot: () => state,
    start,
    async setTalking(pressed) {
      const session = active
      const interrupt = realtime && pressed && (state.phase === 'speaking' || state.phase === 'thinking')
      if (!session?.pipeline || (!interrupt && state.phase !== (pressed ? 'ready' : 'listening'))) return false
      // An old drain can complete before the pipeline applies this press.
      if (realtime && pressed) session.turnId = undefined
      update(pressed ? 'listening' : 'thinking')
      diagnostic(pressed ? 'pressed' : 'released')
      try {
        await session.pipeline.setMicrophoneMuted(!pressed)
        return active === session
      } catch {
        if (active === session) {
          if (realtime) {
            session.error = 'microphone_failed'
            await end()
          } else update('ready')
        }
        return false
      }
    },
    end,
    async startPairing() {
      if (pairing && (state.phase === 'failed' || state.phase === 'unpaired')) await stopPairing()
      checkIdle()
      const identity = metadata()
      if (!identity.sdkReady) {
        update('unpaired', { sdkReady: false })
        return false
      }
      const setup = { account: undefined, generation: undefined, controller: undefined }
      setup.controller = createPairingController({
        identity,
        setupComplete: false,
        createNative: (args) => new PairingNative(args),
        createPeripheral: createPairingPeripheral,
        createAccount: (native, generation) => new AccountSession(native, generation),
        coordinator: {
          acceptProvision(account, generation) {
            setup.account = account
            setup.generation = generation
          },
          close() {
            setup.account?.close()
          },
        },
        onChange({ phase, name }) {
          if (pairing !== setup || setup.stopping || phase === 'closed') return
          if (phase === 'failed' || phase === 'disconnected') {
            // Once committed, finish authentication even if the phone has gone away.
            if (!setup.saved) void failPairing(setup, 'pairing_failed')
          } else if (phase === 'confirm' || phase === 'review') update(phase, { name })
          else update('pairing', { name })
        },
      })
      pairing = setup
      try {
        setup.controller.start()
      } catch {
        await failPairing(setup, 'pairing_failed')
        return false
      }
      if (!setup.stopping) return true
      await setup.stopping
      return false
    },
    async confirmPairing() {
      const setup = pairing
      if (!setup) return false
      const confirmed = await setup.controller.confirmPhysical()
      if (!setup.stopping) return confirmed
      await setup.stopping
      return false
    },
    async savePairing() {
      const setup = pairing
      if (setup?.stopping) {
        await setup.stopping
        return false
      }
      if (state.phase !== 'review' || !setup?.account) return false
      update('pairing', { name: state.name })
      if (setup.stopping) {
        await setup.stopping
        return false
      }
      if (!networkReady()) {
        await setup.controller.reportProgress('wifi_failed')
        await failPairing(setup, 'pairing_wifi_unavailable')
        return false
      }
      try {
        if (!setup.account.current(setup.generation)) {
          await failPairing(setup, 'pairing_failed')
          return false
        }
        if (setup.account.commitApproved(setup.generation)?.saved !== true) throw new Error('Muse account not saved')
        recovery.pendingEnd = undefined
        setup.saved = true
      } catch {
        await setup.controller.reportProgress('error_storage')
        await failPairing(setup, 'pairing_save_failed')
        return false
      }
      const wifiReported = await setup.controller.reportProgress('wifi_connected')
      if (pairing !== setup || setup.stopping) return false
      try {
        const result = await setup.account.connectApproved(setup.generation)
        if (pairing !== setup || setup.stopping) return false
        if (result?.prepared !== true) throw new Error('Muse account unavailable')
      } catch {
        if (pairing === setup && !setup.stopping) {
          await setup.controller.reportProgress('auth_failed')
          await failPairing(setup, 'pairing_auth_failed')
        }
        return false
      }
      const authReported = await setup.controller.reportProgress('auth_ok')
      if (pairing !== setup || setup.stopping) return false
      if (!wifiReported || !authReported) {
        await failPairing(setup, 'pairing_notify_failed')
        return false
      }
      await stopPairing()
      update('idle')
      return true
    },
    async cancelPairing() {
      if (pairing) {
        await stopPairing()
        update('idle')
      }
    },
    close() {
      shutdown ??= Promise.resolve().then(async () => {
        await Promise.all([end(), stopPairing()])
      })
      return shutdown
    },
  }
}
