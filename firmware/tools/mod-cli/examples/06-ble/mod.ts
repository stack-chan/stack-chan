import { defineMod, type ModSetup } from 'mod-kit'
import type { JsonValue, LocalPeerSession } from 'local-peer-types'

const SERVICE = 'tech.stackchan.api-study.ble-v1'
const MESSAGE_TYPE = 'fixed-lab-message'
const START_KEY = 'api-study-06-ble-start'
const STOP_KEY = 'api-study-06-ble-stop'

function isPing(payload: JsonValue): boolean {
  return payload !== null && typeof payload === 'object' && !Array.isArray(payload) && payload.text === 'PING'
}

const setup: ModSetup = (context, _options, scope) => {
  const localPeer = context.connectivity?.localPeer
  if (!localPeer) {
    trace('[api-study] 06-ble ready; unsupported: Stack-chan localPeer capability is absent\n')
    return
  }

  let closed = false
  let generation = 0
  let session: LocalPeerSession | undefined
  let unsubscribe: (() => void) | undefined
  let opening: Promise<void> | undefined
  let reply: Promise<void> | undefined

  function stop() {
    generation += 1
    const current = session
    const removeSubscription = unsubscribe
    session = undefined
    unsubscribe = undefined
    try {
      removeSubscription?.()
    } finally {
      current?.close()
    }
  }

  function start() {
    if (!localPeer || closed || opening || session) return
    const selectedGeneration = generation
    opening = Promise.resolve().then(async () => {
      if (selectedGeneration !== generation) return
      const result = await localPeer.open({ transport: 'ble', service: SERVICE, displayName: 'api-study-06' })
      if (result.ok === false) throw new Error(`${result.error.code}: ${result.error.message}`)
      const opened = result.value
      if (selectedGeneration !== generation) {
        opened.close()
        return
      }
      session = opened
      unsubscribe = opened.subscribe(MESSAGE_TYPE, (message) => {
        if (session !== opened || reply || !isPing(message.payload)) return
        trace('[api-study] 06-ble received PING from the connected central\n')
        reply = Promise.resolve().then(async () => {
          if (session !== opened) return
          await opened.send(message.peer.id, MESSAGE_TYPE, { text: 'PONG' })
          if (session === opened) trace('[api-study] 06-ble PONG acknowledged\n')
        }).catch(() => {
          if (session === opened) trace('[api-study] 06-ble PONG failed\n')
        }).finally(() => { reply = undefined })
      })
      trace('[api-study] 06-ble peripheral listening for the protocol-compatible central\n')
    }).catch((error: unknown) => {
      if (selectedGeneration !== generation) return
      stop()
      trace(`[api-study] 06-ble start failed: ${String(error)}\n`)
    }).finally(() => { opening = undefined })
    return opening
  }

  const drawer = context.ui.drawer
  scope.own(async () => {
    closed = true
    drawer.removeDrawerButton(START_KEY)
    drawer.removeDrawerButton(STOP_KEY)
    try {
      stop()
    } finally {
      await opening
      await reply
    }
  })
  drawer.addDrawerButton({ key: START_KEY, label: 'Start BLE lab receiver', callback: start })
  drawer.addDrawerButton({ key: STOP_KEY, label: 'Stop BLE lab receiver', callback: stop })
  trace('[api-study] 06-ble ready; BLE is stopped until explicitly started\n')
}

export const { onContextCreated, onClose } = defineMod({ setup })
