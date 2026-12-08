import { render, screen, within } from '@testing-library/react'
import userEvent from '@testing-library/user-event'
import { describe, expect, it } from 'vitest'

import packageJson from '../../package.json'
import { AppProviders } from '@/app/app-providers'
import { AppShell } from '@/app/app-shell'

describe('AppShell', () => {
  it('shows the web version alongside Stack-chan in the tool menu', async () => {
    const user = userEvent.setup()
    render(
      <AppProviders>
        <AppShell current="home" surfaceName="ホーム" rootHref="/">
          <div />
        </AppShell>
      </AppProviders>
    )

    await user.click(screen.getByRole('button', { name: 'ツールメニューを開く' }))

    const dialog = screen.getByRole('dialog', {
      name: 'Webツール',
      description: `Stack-chan v${packageJson.version}`,
    })
    expect(within(dialog).getByText('Stack-chan')).toBeVisible()
    expect(within(dialog).getByText(`v${packageJson.version}`)).toBeVisible()
  })
})
