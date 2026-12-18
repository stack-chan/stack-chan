import { localize } from 'localization'
import { Container, Label, Style } from 'piu/MC'
import { ActionButton } from 'ui-controls'
import { UI, uiFont, uiStyles } from 'ui-theme'

const messages = {
  starting: ['muse.starting'],
  waiting: ['muse.waiting', 'muse.selectDevice'],
  confirm: ['muse.request', 'muse.checkDevice'],
  receiving: ['muse.receiving', 'muse.stayOpen'],
  review: ['muse.review', 'muse.replace'],
  checking: ['muse.checking'],
  saving: ['muse.saving', 'muse.noUndo'],
  done: ['muse.done', 'muse.startHint'],
  wifi: ['muse.offline', 'muse.wifiRequired'],
  sdk: ['muse.sdkMissing', 'muse.sdkTokenRequired'],
  failed: ['muse.interrupted', 'muse.retry'],
  storage: ['muse.storage', 'muse.retryPairing'],
  notify: ['muse.notifyFailed', 'muse.checkPhone'],
  auth: ['muse.auth', 'muse.retryAuth'],
  busy: ['muse.busy'],
}

export type PairingStep = keyof typeof messages

export function createPairingScreen(width: number, height: number, advance: () => void, leave: () => void) {
  const styles = uiStyles()
  const center = Math.floor(width / 2)
  const middle = Math.floor(height / 2)
  const centered = { horizontal: 'center', vertical: 'middle' } as const
  const status = new Label(null, {
    name: 'status',
    left: 0,
    right: 0,
    top: Math.max(0, middle - 108),
    height: 24,
    style: new Style({ font: uiFont(), color: UI.colors.accent, ...centered }),
  })
  const hint = new Label(null, {
    name: 'hint',
    left: 0,
    right: 0,
    top: Math.max(28, middle - 74),
    height: 24,
    style: styles.button,
  })
  const device = new Label(null, {
    name: 'deviceName',
    left: 0,
    right: 0,
    top: middle - 32,
    height: 40,
    style: new Style({ font: 'OpenSans-Regular-24', color: UI.colors.text, ...centered }),
  })
  const buttons = new Container(null, { left: 0, right: 0, top: middle + 42, height: 52 })
  const content = new Container(null, { width, height, skin: styles.screen, contents: [status, hint, device, buttons] })

  function render(step: PairingStep, name: string) {
    const [title, instruction] = messages[step]
    status.string = localize(title)
    hint.string = instruction ? localize(instruction) : ''
    device.string = step === 'waiting' || step === 'confirm' || step === 'review' || step === 'receiving' ? name : ''
    buttons.empty()
    if (step === 'saving') return
    const canAdvance = step === 'confirm' || step === 'review'
    const canCancel =
      canAdvance || step === 'starting' || step === 'waiting' || step === 'receiving' || step === 'checking'
    buttons.add(
      new ActionButton(
        { name: 'museLeave', icon: 'close', label: localize(canCancel ? 'muse.cancel' : 'muse.close'), onTap: leave },
        { left: center - (canAdvance ? 130 : 62), width: 124, top: 0, height: 52 },
      ),
    )
    if (canAdvance) {
      buttons.add(
        new ActionButton(
          {
            name: 'museAdvance',
            icon: 'check',
            label: localize(step === 'confirm' ? 'muse.confirm' : 'muse.save'),
            tone: 'accent',
            onTap: advance,
          },
          { left: center + 6, width: 124, top: 0, height: 52 },
        ),
      )
    }
  }

  return { content, render }
}
