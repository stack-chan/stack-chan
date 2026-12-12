import { fireEvent, render, screen } from '@testing-library/react'
import userEvent from '@testing-library/user-event'
import { describe, expect, it, vi } from 'vitest'

import { I18nProvider } from '@/app/i18n-provider'
import { exportMod, moveCue, sample, setKey } from './model'
import { SceneStudioPage } from './scene-studio-page'

vi.mock('./scene-preview', () => ({
  ScenePreview: ({
    onPosition,
    onPlaying,
    disabled,
  }: {
    onPosition: (position: number) => void
    onPlaying: (playing: boolean) => void
    disabled: boolean
  }) => (
    <button
      type="button"
      disabled={disabled}
      onClick={() => {
        onPlaying(true)
        onPosition(4100)
      }}
    >
      WASM テスト再生
    </button>
  ),
}))

function openStudio() {
  const result = render(
    <I18nProvider>
      <SceneStudioPage />
    </I18nProvider>
  )
  return {
    ...result,
    cursor: screen.getByRole('slider', { name: '編集カーソル' }),
    source: screen.getByRole<HTMLTextAreaElement>('textbox', { name: 'MOD コード' }),
    copy: screen.getByRole('button', { name: 'コードをコピー' }),
  }
}

describe('Scene Studio', () => {
  it('moves an entire time group, then edits and moves a single track key', async () => {
    const user = userEvent.setup()
    const writeText = vi.spyOn(navigator.clipboard, 'writeText')
    const { cursor, source, copy } = openStudio()

    await user.click(screen.getByRole('button', { name: '時刻グループ 2000 ms' }))
    const time = screen.getByRole('spinbutton', { name: '時刻（ms）' })
    fireEvent.change(time, { target: { value: '2500' } })
    expect(copy).toBeDisabled()
    await user.click(screen.getByRole('button', { name: '時刻を適用' }))
    expect(cursor).toHaveValue('2500')
    for (const track of ['表情', '手のポーズ', '小道具', 'エフェクト']) {
      expect(screen.getByRole('button', { name: `${track}・2500 ms` })).toBeVisible()
    }

    await user.click(screen.getByRole('button', { name: '表情・2500 ms' }))
    await user.selectOptions(screen.getByRole('combobox', { name: '表情' }), 'HAPPY')
    fireEvent.change(time, { target: { value: '2800' } })
    await user.click(screen.getByRole('button', { name: '時刻を適用' }))
    expect(screen.getByRole('button', { name: '表情・2800 ms' })).toBeVisible()
    expect(screen.queryByRole('button', { name: '表情・2500 ms' })).toBeNull()
    expect(screen.getByRole('button', { name: '手のポーズ・2500 ms' })).toBeVisible()

    const expected = exportMod(setKey(moveCue(sample, 2000, 2500), 'expression', 2500, 2800, 'HAPPY'))
    expect(source).toHaveValue(expected)
    await user.click(copy)
    expect(writeText).toHaveBeenCalledWith(expected)
    expect(screen.getByText('コードをコピーしました。')).toBeVisible()
  })

  it('adds a track key at the cursor and deletes it without changing other tracks', async () => {
    const user = userEvent.setup()
    const { cursor, source } = openStudio()
    await user.click(screen.getByRole('button', { name: '小道具 トラック' }))
    fireEvent.change(cursor, { target: { value: '1500' } })
    await user.click(screen.getByRole('button', { name: 'キーを追加' }))
    expect(screen.getByRole('button', { name: '小道具・1500 ms' })).toHaveAttribute('aria-pressed', 'true')
    await user.selectOptions(screen.getByRole('combobox', { name: '小道具' }), 'none')
    expect(source).toHaveValue(exportMod(setKey(sample, 'prop', null, 1500, 'none')))

    await user.click(screen.getByRole('button', { name: 'キーを削除' }))
    expect(screen.queryByRole('button', { name: '小道具・1500 ms' })).toBeNull()
    expect(source).toHaveValue(exportMod(sample))
  })

  it('rejects invalid times and shrinking the timeline past a key', () => {
    const { source, copy } = openStudio()
    fireEvent.click(screen.getByRole('button', { name: '表情・2000 ms' }))
    const time = screen.getByRole('spinbutton', { name: '時刻（ms）' })
    const apply = screen.getByRole('button', { name: '時刻を適用' })
    for (const invalid of ['', '3000.5', '0', '6000']) {
      fireEvent.change(time, { target: { value: invalid } })
      fireEvent.click(apply)
      expect(screen.getByRole('alert')).toHaveTextContent('0〜5999')
      expect(copy).toBeDisabled()
      expect(screen.getByRole('button', { name: 'WASM テスト再生' })).toBeDisabled()
      expect(source).toHaveValue('')
    }

    fireEvent.change(time, { target: { value: '5999' } })
    fireEvent.click(apply)
    expect(screen.getByRole('button', { name: '表情・5999 ms' })).toBeVisible()
    const duration = screen.getByRole('spinbutton', { name: '長さ（ms）' })
    fireEvent.change(duration, { target: { value: '5999' } })
    fireEvent.click(screen.getByRole('button', { name: '長さを適用' }))
    expect(screen.getByRole('alert')).toHaveTextContent('最後のキーより後')
    expect(copy).toBeDisabled()
    fireEvent.change(duration, { target: { value: '7000' } })
    fireEvent.click(screen.getByRole('button', { name: '長さを適用' }))
    expect(screen.queryByRole('alert')).toBeNull()
    expect(copy).toBeEnabled()
    expect(screen.getByRole('slider')).toHaveAttribute('max', '7000')
  })

  it('shows evaluated track values at the editing or real playback position with separate playheads', () => {
    const { cursor, container } = openStudio()
    fireEvent.change(cursor, { target: { value: '2000' } })
    const hands = screen.getByRole('button', { name: '手のポーズ トラック' })
    expect(hands).toHaveTextContent('考えるポーズ')
    expect(container.querySelector('.scene-studio-playback-head')).toBeNull()

    fireEvent.click(screen.getByRole('button', { name: 'WASM テスト再生' }))
    expect(hands).toHaveTextContent('指を立てる')
    expect(screen.getByRole('button', { name: '表情 トラック' })).toHaveTextContent('うれしい')
    expect(screen.getByRole('button', { name: '小道具 トラック' })).toHaveTextContent('なし')
    expect(screen.getByRole('button', { name: 'エフェクト トラック' })).toHaveTextContent('ひらめき')
    expect(cursor).toHaveValue('2000')
    expect(container.querySelector('.scene-studio-playback-head')).toBeVisible()
    expect(screen.getByText('4.100 s')).toBeVisible()
  })

  it('selects the visible MOD source for manual copy if clipboard access fails', async () => {
    const user = userEvent.setup()
    vi.spyOn(navigator.clipboard, 'writeText').mockRejectedValue(new Error('Clipboard unavailable'))
    const { source, copy } = openStudio()

    await user.click(copy)

    expect(screen.getByText('選択したコードを手動でコピーしてください。')).toBeVisible()
    expect(source).toHaveFocus()
    expect(source.selectionStart).toBe(0)
    expect(source.selectionEnd).toBe(source.value.length)
  })
})
