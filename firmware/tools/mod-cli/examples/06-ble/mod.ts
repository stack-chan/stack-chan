import { defineMod } from 'mod-kit'
import type { JsonValue, LocalPeerSession } from 'local-peer-types'

const SERVICE = 'tech.stackchan.api-study.ble-v1'
const MESSAGE_TYPE = 'fixed-lab-message'
const START_KEY = 'api-study-06-ble-start'
const STOP_KEY = 'api-study-06-ble-stop'

function isPing(payload: JsonValue): boolean {
  return payload !== null && typeof payload === 'object' && !Array.isArray(payload) && payload.text === 'PING'
}

export default defineMod({
  setup(context) {
    const localPeer = context.connectivity?.localPeer
    if (!localPeer) {
      context.log.info('[api-study] 06-ble ready; unsupported: Stack-chan localPeer capability is absent')
      return
    }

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
      if (!localPeer || context.lifecycle.closed || opening || session) return
      const selectedGeneration = generation
      opening = Promise.resolve().then(async () => {
        if (context.lifecycle.closed || selectedGeneration !== generation) return
        const result = await localPeer.open({ transport: 'ble', service: SERVICE, displayName: 'api-study-06' })
        if (!result.ok) throw new Error(`${result.error.code}: ${result.error.message}`)
        const opened = result.value
        if (selectedGeneration !== generation) {
          opened.close()
          return
        }
        session = opened
        unsubscribe = opened.subscribe(MESSAGE_TYPE, (message) => {
          if (context.lifecycle.closed || session !== opened || reply || !isPing(message.payload)) return
          context.log.info('[api-study] 06-ble received PING from the connected central')
          reply = Promise.resolve().then(async () => {
            if (context.lifecycle.closed || session !== opened) return
            await opened.send(message.peer.id, MESSAGE_TYPE, { text: 'PONG' })
            if (session === opened) context.log.info('[api-study] 06-ble PONG acknowledged')
          }).catch(() => {
            if (session === opened) context.log.info('[api-study] 06-ble PONG failed')
          }).finally(() => { reply = undefined })
        })
        context.log.info('[api-study] 06-ble peripheral listening for the protocol-compatible central')
      }).catch((error: unknown) => {
        if (context.lifecycle.closed || selectedGeneration !== generation) return
        stop()
        context.log.error(`[api-study] 06-ble start failed: ${String(error)}`)
      }).finally(() => { opening = undefined })
      return opening
    }

    const drawer = context.ui.drawer
    context.lifecycle.onClose(() => reply)
    drawer.addDrawerButton({ key: START_KEY, label: 'Start BLE lab receiver', callback: start })
    drawer.addDrawerButton({ key: STOP_KEY, label: 'Stop BLE lab receiver', callback: stop })
    context.log.info('[api-study] 06-ble ready; BLE is stopped until explicitly started')
  },
})
