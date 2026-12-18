import { waitForStartupChoice } from 'app-default-behavior/startup-choice'
import { startSetupMode } from 'setup-mode'
import { showStartupSplash } from 'startup-splash'
import Timer from 'timer'
import { isSceneStudio } from 'wasm-scene-studio'

const SPLASH_VISIBLE_MS = 8000

export const onLaunch = async (): Promise<boolean> => {
  if (isSceneStudio()) return true
  while (true) {
    const startupChoice = await waitForStartupChoice<ReturnType<typeof showStartupSplash>>({
      timer: Timer,
      showStartupSplash,
      autoBootDelayMs: SPLASH_VISIBLE_MS,
    })
    if (startupChoice.choice === 'boot') return true
    const setupChoice = await startSetupMode(startupChoice.application)
    if (setupChoice === 'boot') return true
  }
}
