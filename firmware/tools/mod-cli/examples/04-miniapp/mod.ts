import { defineMod } from 'mod-kit'
import { Behavior, Container, Label, Skin, Style } from 'piu/MC'
import type { Content } from 'piu/MC'
import type { MiniAppContext, MiniAppDefinition, MiniAppInstance } from 'mini-app'

type CounterState = { count: number; disposed: boolean }
type CounterBehaviorData = { state: CounterState; render: (count: number) => void }
type CloseBehaviorData = { state: CounterState; close: () => void }
let launches = 0
const ink = new Style({ font: 'k8x12-12', color: '#111111', horizontal: 'center', vertical: 'middle' })
const background = new Skin({ fill: '#ffffff' })

class IncrementBehavior extends Behavior {
  private state?: CounterState
  private render?: (count: number) => void

  onCreate(_content: Content, data: CounterBehaviorData) {
    this.state = data.state
    this.render = data.render
  }

  onTouchEnded(_content: Content) {
    const state = this.state
    if (!state || state.disposed) return
    state.count++
    this.render?.(state.count)
  }
}

class CloseBehavior extends Behavior {
  private state?: CounterState
  private close?: () => void

  onCreate(_content: Content, data: CloseBehaviorData) {
    this.state = data.state
    this.close = data.close
  }

  onTouchEnded(_content: Content) {
    if (this.state?.disposed) return
    this.close?.()
  }
}

function createCounter({ width, height, close }: MiniAppContext): MiniAppInstance {
  const state: CounterState = { count: 0, disposed: false }
  const launch = ++launches
  const title = new Label(null, {
    left: 0,
    right: 0,
    top: 0,
    height: 32,
    style: ink,
    string: `Launch ${launch}`,
  })
  let counter: Label
  const render = (count: number) => {
    counter.string = `Counter: ${count} (tap to increment)`
  }
  counter = new Label({ state, render }, {
    left: 0,
    right: 0,
    top: 32,
    bottom: 42,
    active: true,
    style: ink,
    string: '',
    Behavior: IncrementBehavior,
  })
  // Keep the counter state in one behavior and display in one Label; no timers,
  // subscriptions, or network resources survive this instance.
  render(state.count)
  const closeButton = new Label({ state, close }, {
    left: 0,
    right: 0,
    bottom: 0,
    height: 42,
    active: true,
    style: ink,
    string: 'Close mini app',
    Behavior: CloseBehavior,
  })
  const content = new Container(null, {
    left: 0,
    top: 0,
    width,
    height,
    skin: background,
    contents: [title, counter, closeButton],
  })
  let disposed = false
  return {
    content,
    dispose() {
      if (disposed) return
      disposed = true
      state.disposed = true
    },
  }
}

export const counterApp: MiniAppDefinition = {
  id: 'api-study.counter',
  title: 'Counter',
  create: createCounter,
}

export const { onContextCreated, onClose } = defineMod({
  setup(context, _options, scope) {
    const unregister = context.ui.miniApps.register(counterApp)
    scope.own(() => {
      unregister()
    })
    // This trace means the host MiniApp registry accepted the definition.
    trace('[api-study] 04-miniapp ready\n')
    context.ui.showBalloon('Counter registered. Open it from the mini-app launcher; close and reopen to check lifecycle.')
    trace('[04-miniapp] registered api-study.counter\n')
  },
})
