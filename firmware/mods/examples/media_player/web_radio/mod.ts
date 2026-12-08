import { defineMod } from 'mod-kit'
import { createWebRadioDeps } from 'web-radio-adapters'
import { STATIONS } from 'web-radio-config'
import { createRadioApp } from 'web-radio-workflow'

export const { onContextCreated, onClose } = defineMod({
  setup(context) {
    const app = createRadioApp(createWebRadioDeps(context, STATIONS))
    context.lifecycle.onClose(() => app.stop())
    void app.start().catch(() => {})
  },
})
