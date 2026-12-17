import { defineMod } from 'mod-kit'
import Modules from 'modules'
import { openLiveMode } from 'ptbr-voice-live'
import { createModeController } from 'ptbr-voice-modes'

export default defineMod({
  setup(context, option) {
    const config = /** @type {{ geminiLive?: Record<string, unknown> }} */ (
      Modules.has('mod/config') ? Modules.importNow('mod/config') : {}
    )
    const local = config.geminiLive
    const apiKey = typeof local?.apiKey === 'string' && local.apiKey.trim() ? local.apiKey : option.config.ai?.token
    const settings = { ...local, apiKey }

    let modes
    const choice = {
      key: 'ai-conversation:mode',
      label: 'Conversa com IA',
      kind: /** @type {const} */ ('choice'),
      value: 'off',
      options: [
        { value: 'off', label: 'Desligada' },
        { value: 'live', label: 'Conversa Gemini' },
      ],
      callback(mode) {
        if (context.lifecycle.closed) return
        if (mode !== 'off' && mode !== 'live') return
        context.ui.closeDrawer()
        return modes?.select(mode)
      },
    }

    modes = createModeController(
      (_mode) => openLiveMode(context, settings),
      () => context.ui.showBalloon('Não foi possível trocar o modo de conversa'),
      (mode) => {
        if (context.lifecycle.closed) return
        choice.value = mode
        // The host copies the button spec on registration, so mutating
        // choice.value alone would not update the drawer. Re-registering
        // the same key replaces the button with the current value.
        context.ui.drawer.addDrawerButton(choice)
      },
    )
    context.lifecycle.onClose(() => modes.close())

    context.ui.drawer.addDrawerButton(choice)
  },
})
