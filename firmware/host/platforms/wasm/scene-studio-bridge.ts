import type { StackchanContext } from 'capabilities'
import { createSceneStudioScrubber } from 'wasm-scene-studio-scrub'

const openListener = native('xs_stackchan_scene_studio_listen')
const closeListener = native('xs_stackchan_scene_studio_close')
const sceneStudioEnabled = native('xs_stackchan_scene_studio_enabled')

class SceneStudioListener extends Native('xs_stackchan_scene_studio_destroy') {
  constructor(readonly receive: (message: string) => void) {
    super()
    openListener.call(this)
  }

  close(): void {
    closeListener.call(this)
  }
}

export function isSceneStudio(): boolean {
  return sceneStudioEnabled()
}

export function installSceneStudio(context: StackchanContext): void {
  if (!isSceneStudio()) return
  const scrubber = createSceneStudioScrubber(context.scene, (reason) =>
    trace(`[scene-studio] scrub failed: ${reason}\n`),
  )
  const listener = new SceneStudioListener(scrubber.receive)
  context.lifecycle.onClose(() => {
    listener.close()
    return scrubber.close()
  })
}
