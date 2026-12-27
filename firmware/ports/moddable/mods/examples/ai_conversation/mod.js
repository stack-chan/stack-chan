import { openCascadedMode } from 'ai-conversation-cascaded'
import { openLiveMode } from 'ai-conversation-live'
import { createModeController } from 'ai-conversation-modes'
import { defineMod } from 'mod-kit'
import Modules from 'modules'

export default defineMod({
  setup(context, option) {
    const config = /** @type {{ openaiLive?: Record<string, unknown> }} */ (
      Modules.has('mod/config') ? Modules.importNow('mod/config') : {}
    )
    const local = config.openaiLive
    const apiKey = typeof local?.apiKey === 'string' && local.apiKey.trim() ? local.apiKey : option.config.ai?.token
    const modes = createModeController(
      (mode) =>
        mode === 'live' ? openLiveMode(context, { ...local, apiKey }) : openCascadedMode(context, option.config),
      () => context.ui.showBalloon('Could not switch conversation mode'),
      (value) => context.ui.drawer.addDrawerButton({ ...choice, value }),
    )
    context.lifecycle.onClose(() => modes.close())
    const choice = {
      key: 'ai-conversation:mode',
      label: 'AI conversation',
      kind: /** @type {const} */ ('choice'),
      value: 'off',
      options: [
        { value: 'off', label: 'Off' },
        { value: 'cascaded', label: 'Cascaded' },
        { value: 'live', label: 'Live WebRTC' },
      ],
      callback(mode) {
        if (context.lifecycle.closed) return
        if (mode !== 'off' && mode !== 'cascaded' && mode !== 'live') return
        context.ui.closeDrawer()
        return modes.select(mode)
      },
    }
    context.ui.drawer.addDrawerButton(choice)
  },
})
