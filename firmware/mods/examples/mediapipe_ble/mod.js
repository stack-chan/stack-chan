import { Hands } from 'hands'
import { MEDIAPIPE_BLE_MESSAGE_TYPE, MEDIAPIPE_BLE_SERVICE } from 'mediapipe-tracking-message'
import { TRACKING_TICK_MS, TrackingReceiver } from 'mediapipe-tracking-receiver'
import { defineMod } from 'mod-kit'
import Timer from 'timer'

const DISPLAY_NAME = 'stackchan-mediapipe'
const EFFECT_KEY = 'mediapipe-tracked-hands'

export default defineMod({
  async setup(context) {
    const localPeer = context.connectivity.localPeer
    if (!localPeer || !context.motion) {
      context.log.warn('[mediapipe-ble] BLE Local Peer or motion is unavailable on this device')
      return
    }

    const opened = await localPeer.open({
      transport: 'ble',
      service: MEDIAPIPE_BLE_SERVICE,
      displayName: DISPLAY_NAME,
    })
    if (context.lifecycle.closed) return
    if (!opened.ok) {
      context.log.warn(`[mediapipe-ble] startup failed: ${opened.error.message}`)
      return
    }

    const hands = new Hands({})
    const receiver = new TrackingReceiver(context, hands)
    context.ui.addEffect(hands, EFFECT_KEY)
    context.lifecycle.onClose(() => {
      try {
        receiver.close()
      } finally {
        context.ui.removeEffect(hands)
      }
    })
    opened.value.subscribe(MEDIAPIPE_BLE_MESSAGE_TYPE, (message) => {
      if (context.lifecycle.closed) return
      if (!receiver.receive(message.payload)) {
        context.log.warn(`[mediapipe-ble] rejected invalid payload from ${message.peer.id}`)
      }
    })
    const timer = Timer.repeat(() => {
      if (!context.lifecycle.closed) receiver.tick()
    }, TRACKING_TICK_MS)
    context.lifecycle.onClose(() => Timer.clear(timer))
    context.log.info('[mediapipe-ble] ready for a browser connection')
  },
})
