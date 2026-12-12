import { act, fireEvent, render, screen } from '@testing-library/react'
import userEvent from '@testing-library/user-event'
import { describe, expect, it, vi } from 'vitest'

import { I18nProvider } from '@/app/i18n-provider'
import { durationMs, exportMod, sample } from './model'
import { SceneStudioPage } from './scene-studio-page'

function openStudio() {
  render(
    <I18nProvider>
      <SceneStudioPage />
    </I18nProvider>
  )
  return {
    preview: screen.getByRole('img'),
    position: screen.getByRole('slider', { name: '再生位置' }),
    source: screen.getByRole<HTMLTextAreaElement>('textbox', { name: 'MOD コード' }),
  }
}

describe('Scene Studio', () => {
  it('edits a keyframe, scrubs across its updated boundary, and copies the resulting MOD', async () => {
    const user = userEvent.setup()
    const writeText = vi.spyOn(navigator.clipboard, 'writeText')
    const { preview, position, source } = openStudio()

    expect(preview).toHaveAttribute('data-prop', 'book')
    await user.click(screen.getByRole('button', { name: /キーフレーム 2/ }))
    const time = screen.getByRole('spinbutton', { name: '時刻（ms）' })
    await user.clear(time)
    await user.type(time, '2500')
    expect(screen.getByRole('button', { name: 'コードをコピー' })).toBeDisabled()
    await user.click(screen.getByRole('button', { name: '時刻を適用' }))
    expect(position).toHaveValue('2500')

    await user.selectOptions(screen.getByRole('combobox', { name: '表情' }), 'HAPPY')
    await user.selectOptions(screen.getByRole('combobox', { name: '手のポーズ' }), 'open')
    await user.selectOptions(screen.getByRole('combobox', { name: '小道具' }), 'book')
    await user.selectOptions(screen.getByRole('combobox', { name: 'エフェクト' }), 'idea')
    expect(preview).toHaveAttribute('data-expression', 'HAPPY')
    expect(preview).toHaveAttribute('data-hands', 'open')
    expect(preview).toHaveAttribute('data-prop', 'book')
    expect(preview).toHaveAttribute('data-effect', 'idea')

    fireEvent.change(position, { target: { value: '2499' } })
    expect(preview).toHaveAttribute('data-hands', 'book')
    expect(screen.getByRole('heading', { name: 'キーフレーム 2 の編集' })).toBeVisible()
    fireEvent.change(position, { target: { value: '2500' } })
    expect(preview).toHaveAttribute('data-hands', 'open')

    const expectedCode = exportMod([
      sample[0],
      { atMs: 2500, expression: 'HAPPY', hands: 'open', prop: 'book', effect: 'idea' },
      sample[2],
    ])
    expect(source).toHaveValue(expectedCode)
    await user.click(screen.getByRole('button', { name: 'コードをコピー' }))
    expect(writeText).toHaveBeenCalledWith(expectedCode)
    expect(screen.getByRole('status')).toHaveTextContent('コードをコピーしました。')
  })

  it('rejects empty, fractional, duplicate, and out-of-range times and shows a cue at 5999 ms', () => {
    const { position, preview, source } = openStudio()
    fireEvent.click(screen.getByRole('button', { name: /キーフレーム 3/ }))
    const time = screen.getByRole('spinbutton', { name: '時刻（ms）' })
    const apply = screen.getByRole('button', { name: '時刻を適用' })
    const copy = screen.getByRole('button', { name: 'コードをコピー' })

    for (const invalid of ['', '3000.5', '2000', '6000']) {
      fireEvent.change(time, { target: { value: invalid } })
      fireEvent.click(apply)
      expect(screen.getByRole('alert')).toHaveTextContent('2001〜5999')
      expect(position).toHaveValue('4000')
      expect(copy).toBeDisabled()
      expect(source).toHaveValue('')
    }

    fireEvent.change(time, { target: { value: '5999' } })
    fireEvent.click(apply)
    expect(screen.queryByRole('alert')).toBeNull()
    expect(copy).toBeEnabled()
    expect(position).toHaveValue('5999')
    expect(preview).toHaveAttribute('data-effect', 'idea')
  })

  it('pauses and replays the same timeline used for scrubbing', () => {
    let tick: FrameRequestCallback | undefined
    vi.spyOn(performance, 'now').mockReturnValue(0)
    vi.spyOn(window, 'requestAnimationFrame').mockImplementation((callback) => {
      tick = callback
      return 1
    })
    vi.spyOn(window, 'cancelAnimationFrame').mockImplementation(() => {
      tick = undefined
    })
    const { preview, position } = openStudio()

    fireEvent.click(screen.getByRole('button', { name: '再生' }))
    act(() => tick?.(2100))
    expect(preview).toHaveAttribute('data-hands', 'think')
    fireEvent.click(screen.getByRole('button', { name: '一時停止' }))
    expect(position).toHaveValue('2100')
    expect(tick).toBeUndefined()

    fireEvent.change(position, { target: { value: '3900' } })
    fireEvent.click(screen.getByRole('button', { name: '再生' }))
    act(() => tick?.(150))
    expect(preview).toHaveAttribute('data-hands', 'point')
    act(() => tick?.(2200))
    expect(position).toHaveValue(String(durationMs))
    fireEvent.click(screen.getByRole('button', { name: 'もう一度再生' }))
    expect(position).toHaveValue('0')
    expect(preview).toHaveAttribute('data-hands', 'book')
  })

  it('selects the visible MOD source for manual copy when the clipboard is unavailable', async () => {
    const user = userEvent.setup()
    vi.spyOn(navigator.clipboard, 'writeText').mockRejectedValue(new Error('Clipboard unavailable'))
    const { source } = openStudio()

    await user.click(screen.getByRole('button', { name: 'コードをコピー' }))

    expect(screen.getByRole('status')).toHaveTextContent('選択したコードを手動でコピーしてください。')
    expect(source).toHaveFocus()
    expect(source.selectionStart).toBe(0)
    expect(source.selectionEnd).toBe(source.value.length)
  })
})
