import * as DefaultBehavior from 'app-default-behavior/on-context-created'
import { defineMod } from 'mod-kit'
import Modules from 'modules'
import { installMuseConversationUI, type MuseProvider } from 'muse-mod/ui'

function getMuseProvider(): MuseProvider | undefined {
  try {
    if (!Modules.has('stackchan/muse-conversation')) return
    const provider = Modules.importNow('stackchan/muse-conversation', true) as Partial<MuseProvider> | undefined
    if (typeof provider?.isMusePaired === 'function' && typeof provider.createMuseConversationControl === 'function')
      return provider as MuseProvider
  } catch {
    return undefined
  }
}

export default defineMod({
  async setup(context, options) {
    if (typeof DefaultBehavior.setupDefaultBehavior !== 'function') {
      context.lifecycle.onClose(() => DefaultBehavior.onClose())
      await DefaultBehavior.onContextCreated(context, options)
    } else {
      const provider = context.audio.microphone ? getMuseProvider() : undefined
      await DefaultBehavior.setupDefaultBehavior(context, options, !provider)
      if (provider) return installMuseConversationUI(context, provider)
    }
    // An older Host may also lack Muse localization keys.
    context.ui.showBalloon('Muse: update Host')
  },
})
