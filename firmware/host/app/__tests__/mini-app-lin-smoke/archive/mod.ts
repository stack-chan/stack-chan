import type { StackchanContext } from 'capabilities'
import { runMiniAppSmoke } from 'mini-app-smoke-behavior'
import Timer from 'timer'

type SmokeContext = Parameters<typeof runMiniAppSmoke>[0] & {
  lifecycle: StackchanContext['lifecycle']
  audio: StackchanContext['audio']
}

let closeGate: Promise<void> | undefined
let closeCount = 0
let closingContext: SmokeContext | undefined
let reentrantClose: ReturnType<StackchanContext['lifecycle']['close']> | undefined

function assert(condition: unknown, message: string): asserts condition {
  if (!condition) throw new Error(`[MiniApp Lin Smoke] ${message}`)
}

const behavior = {
  onLaunch() {
    trace('[MiniApp Lin Smoke] combined archive MOD loaded\n')
    return true
  },
  async onContextCreated(context: SmokeContext) {
    for (const key of ['say', 'setPose', 'button', 'drawer', 'showBalloon']) {
      assert(!(key in context), `flat API must not exist at runtime: ${key}`)
    }
    await runMiniAppSmoke(context)
    let releaseClose: () => void = () => {}
    closeGate = new Promise((resolve) => {
      releaseClose = resolve
    })
    closingContext = context
    const first = context.lifecycle.close()
    const second = context.lifecycle.close()
    assert(first === second, 'concurrent context close must share its completion')
    let firstFinished = false
    let secondFinished = false
    void first.then(() => {
      firstFinished = true
    })
    void second.then(() => {
      secondFinished = true
    })
    await new Promise<void>((resolve) => Timer.set(() => resolve(), 10))
    assert(closeCount === 1, 'real context must invoke its MOD cleanup once')
    assert(reentrantClose === first, 'cleanup reentry must wait for the same resource release')
    assert(!firstFinished && !secondFinished, 'every close caller must wait for MOD resource release')
    releaseClose()
    const outcomes = await Promise.all([first, second])
    assert(
      outcomes.every((result) => result.ok),
      'the public close result must report successful release',
    )
    assert(firstFinished && secondFinished, 'resource release must complete every close caller')
    assert(context.lifecycle.close() === first, 'closed context must retain the same completion')
    assert(closeCount === 1, 'repeated close must not release the MOD resource twice')
    const spoken = await context.audio.say('not played after close')
    assert(spoken.ok === false && spoken.error.code === 'context-closed', 'closed audio must return an error')
    trace('[MiniApp Lin Smoke] context cleanup ok\n')
  },
  onClose() {
    closeCount++
    reentrantClose = closingContext?.lifecycle.close()
    return closeGate
  },
}

export default behavior
