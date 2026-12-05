import { HAND_PROP_SPRITES } from 'hand-prop-sprites'
import { defineMod } from 'mod-kit'
import { Content, type Content as PiuContent, Texture } from 'piu/MC'
import { HandPropAnimation } from 'stackchan/ui/hand-props'

const animations = Object.keys(HAND_PROP_SPRITES) as Array<keyof typeof HAND_PROP_SPRITES>

export const { onContextCreated, onClose } = defineMod({
  setup({ ui }, _option, scope) {
    const player = HandPropAnimation.create({
      ui,
      primary: new Texture('hand-props-outer-mask.png'),
      secondary: new Texture('hand-props-inner-mask.png'),
      colorLayers: [
        new Texture('hand-props-color-outline.png'),
        new Texture('hand-props-color-fill.png'),
        new Texture('hand-props-color-accent.png'),
      ],
      animations: HAND_PROP_SPRITES,
    })
    scope.own(() => player.close())

    let selection = 0
    player.play(animations[selection])
    const touch = new Content(null, {
      name: 'hand-prop-touch',
      left: 0,
      right: 0,
      top: 0,
      bottom: 0,
      active: true,
      Behavior: class extends Behavior {
        onTouchEnded(content: PiuContent) {
          selection = (selection + 1) % animations.length
          player.play(animations[selection])
          content.bubble('onFaceTouch')
        }
      },
    })
    scope.own(() => ui.removeEffect(touch))
    ui.addEffect(touch)
  },
})
