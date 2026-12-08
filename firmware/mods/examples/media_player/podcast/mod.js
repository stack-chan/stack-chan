import { registerPlayers } from 'media-apps'

export function onContextCreated(context) {
  if (typeof context.audio.media?.open !== 'function') {
    context.ui.showBalloon(context.i18n.localize('podcast.hostRequired'))
    return
  }
  registerPlayers(context)
}
