import type { Application } from 'piu/MC'
import { Label } from 'piu/MC'

export async function startSetupMode(application: Application) {
  // Settings replaces the splash contents and leaves its last screen attached on boot.
  application.empty()
  application.add(new Label(null, { string: 'Settings' }))
  return 'boot'
}
