import { defineMod } from 'mod-kit'
import { isOk, ok } from 'stackchan-result'

const behavior = defineMod({
  setup(context, _options, scope) {
    const greeting = ok('Hello from an external TypeScript MOD')
    if (isOk(greeting)) context.ui.showBalloon(greeting.value)
    scope.own(() => context.ui.hideBalloon())
    trace('[external-mod] setup ran\n')
  },
})

export const { onContextCreated, onClose } = behavior
