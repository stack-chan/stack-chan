import { defineMod } from 'mod-kit'

export default defineMod({
  setup(context) {
    context.ui.showBalloon('Hello, Stack-chan!')
    context.log.info('[mod-guide] hello shown')
  },
})
