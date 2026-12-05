import { defineMod } from 'mod-kit'

export const { onContextCreated, onClose } = defineMod({
  setup(context) {
    context.ui.showBalloon('Hello, Stack-chan!')
    trace('[mod-guide] hello shown\n')
  },
})
