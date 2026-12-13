import { fireEvent, render, screen } from '@testing-library/react'
import userEvent from '@testing-library/user-event'
import { beforeEach, describe, expect, it, vi } from 'vitest'

import { I18nProvider } from '@/app/i18n-provider'
import * as sceneModel from './model'
import { exportMod, heartSample, moveCue, sample, sceneSample, setKey } from './model'
import { SceneStudioPage } from './scene-studio-page'
import { clearTransfer, readSend, stageEdit, stageSend } from './scene-transfer'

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

function renderStudio() {
  return render(
    <I18nProvider>
      <SceneStudioPage />
    </I18nProvider>
  )
}

function openStudio() {
  const result = renderStudio()
  return {
    ...result,
    cursor: screen.getByRole('slider', { name: '編集カーソル' }),
    source: screen.getByRole<HTMLTextAreaElement>('textbox', { name: 'MOD コード' }),
    copy: screen.getByRole('button', { name: 'コードをコピー' }),
  }
}

beforeEach(() => {
  window.history.replaceState(null, '', '/scene-studio/')
  clearTransfer()
})

describe('Scene Studio', () => {
  it('sends the named, edited draft with the Blockly handoff query when changes are applied', () => {
    openStudio()
    fireEvent.change(screen.getByRole('textbox', { name: 'シーン名' }), { target: { value: ' 読書 ' } })
    fireEvent.click(screen.getByRole('button', { name: '時刻グループ 2000 ms' }))
    fireEvent.change(screen.getByRole('spinbutton', { name: '時刻（ms）' }), { target: { value: '2500' } })
    const send = screen.getByRole('button', { name: 'ブロックエディターに送る' })
    const form = send.closest('form')!
    expect(send).toBeDisabled()
    expect(fireEvent.submit(form)).toBe(false)
    expect(readSend()).toBeNull()

    fireEvent.click(screen.getByRole('button', { name: '時刻を適用' }))
    expect(send).toBeEnabled()
    expect(fireEvent.submit(form)).toBe(true)
    expect(new URL(form.action).pathname).toBe('/editor/')
    expect(Array.from(new FormData(form))).toEqual([['scene', 'send']])
    expect(readSend()).toEqual({ name: '読書', draft: moveCue(sample, 2000, 2500), edit: null })
  })

  it('preserves the original scene ID and project when updating a received draft', () => {
    const original = { id: 'scene-reading', name: '元のシーン', draft: moveCue(sample, 2000, 2500) }
    stageEdit('project-reading', original)
    window.history.replaceState(null, '', '?scene=edit')
    const { source } = openStudio()
    const name = screen.getByRole('textbox', { name: 'シーン名' })
    expect(name).toHaveValue(original.name)
    expect(source).toHaveValue(exportMod(original.draft))
    expect(screen.queryByRole('combobox', { name: 'サンプル' })).not.toBeInTheDocument()
    expect(screen.queryByRole('button', { name: '新しいシーンとして送る' })).not.toBeInTheDocument()
    expect(screen.getByRole('link', { name: 'ブロックエディターに戻る' })).toHaveAttribute('href', '../editor/')

    fireEvent.change(name, { target: { value: '更新したシーン' } })
    fireEvent.click(screen.getByRole('button', { name: '表情・2500 ms' }))
    fireEvent.change(screen.getByRole('combobox', { name: '表情' }), { target: { value: 'HAPPY' } })
    const form = screen.getByRole('button', { name: 'シーンを更新' }).closest('form')!
    expect(fireEvent.submit(form)).toBe(true)
    expect(readSend()).toEqual({
      name: '更新したシーン',
      draft: setKey(original.draft, 'expression', 2500, 2500, 'HAPPY'),
      edit: { projectId: 'project-reading', scene: original },
    })
  })

  it('reopens a pending draft and keeps it after a validation or staging failure', () => {
    const pending = { name: '試し読み', draft: moveCue(sample, 2000, 2500), edit: null }
    stageSend(pending.name, pending.draft, pending.edit)
    window.history.replaceState(null, '', '?scene=retry')
    const { source } = openStudio()
    const name = screen.getByRole('textbox', { name: 'シーン名' })
    const form = screen.getByRole('button', { name: 'ブロックエディターに送る' }).closest('form')!
    expect(name).toHaveValue(pending.name)
    expect(source).toHaveValue(exportMod(pending.draft))

    fireEvent.change(name, { target: { value: ' '.repeat(65) } })
    expect(fireEvent.submit(form)).toBe(false)
    expect(name).toBeInvalid()
    expect(name).toHaveFocus()
    expect(screen.getByRole('alert')).toHaveTextContent('シーン名は 1〜64 文字で入力してください。')
    fireEvent.change(name, { target: { value: '下読み' } })

    vi.spyOn(Storage.prototype, 'setItem').mockImplementationOnce(() => {
      throw new Error('Session storage unavailable')
    })
    expect(fireEvent.submit(form)).toBe(false)
    expect(readSend()).toEqual(pending)
    expect(name).toHaveValue('下読み')
    expect(screen.getByRole('alert')).toHaveTextContent('シーンを送信できませんでした。')
    expect(fireEvent.submit(form)).toBe(true)
    expect(readSend()).toEqual({ ...pending, name: '下読み' })
  })

  it('offers a back link when the edit request has no scene to load', () => {
    window.history.replaceState(null, '', '?scene=edit')
    renderStudio()
    expect(screen.getByRole('alert')).toHaveTextContent('シーンを開けませんでした。')
    expect(screen.getByRole('link', { name: 'ブロックエディターに戻る' })).toHaveAttribute('href', '../editor/')
    expect(screen.queryByRole('textbox', { name: 'シーン名' })).not.toBeInTheDocument()
  })

  it('can send a retried edit as a new scene while preserving the edited timeline', () => {
    const original = { id: 'scene-reading', name: '元のシーン', draft: sample }
    const edit = { projectId: 'project-reading', scene: original }
    const draft = moveCue(sample, 2000, 2500)
    stageSend(original.name, draft, edit)
    window.history.replaceState(null, '', '?scene=retry')
    const { source } = openStudio()
    expect(source).toHaveValue(exportMod(draft))

    fireEvent.change(screen.getByRole('textbox', { name: 'シーン名' }), { target: { value: '読書の別テイク' } })
    const sendAsNew = screen.getByRole('button', { name: '新しいシーンとして送る' })
    const form = sendAsNew.closest('form')!
    expect(fireEvent.submit(form)).toBe(true)
    expect(readSend()).toEqual({ name: '読書の別テイク', draft, edit })
    expect(fireEvent(form, new SubmitEvent('submit', { bubbles: true, cancelable: true, submitter: sendAsNew }))).toBe(
      true
    )
    expect(readSend()).toEqual({ name: '読書の別テイク', draft, edit: null })
  })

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
    for (const track of ['表情', '手と小道具', 'エフェクト']) {
      expect(screen.getByRole('button', { name: `${track}・2500 ms` })).toBeVisible()
    }

    await user.click(screen.getByRole('button', { name: '表情・2500 ms' }))
    await user.selectOptions(screen.getByRole('combobox', { name: '表情' }), 'HAPPY')
    fireEvent.change(time, { target: { value: '2800' } })
    await user.click(screen.getByRole('button', { name: '時刻を適用' }))
    expect(screen.getByRole('button', { name: '表情・2800 ms' })).toBeVisible()
    expect(screen.queryByRole('button', { name: '表情・2500 ms' })).toBeNull()
    expect(screen.getByRole('button', { name: '手と小道具・2500 ms' })).toBeVisible()

    const expected = exportMod(setKey(moveCue(sample, 2000, 2500), 'expression', 2500, 2800, 'HAPPY'))
    expect(source).toHaveValue(expected)
    await user.click(copy)
    expect(writeText).toHaveBeenCalledWith(expected)
    expect(screen.getByText('コードをコピーしました。')).toBeVisible()
  })

  it('adds a track key at the cursor and deletes it without changing other tracks', async () => {
    const user = userEvent.setup()
    const { cursor, source } = openStudio()
    await user.click(screen.getByRole('button', { name: '手と小道具 トラック' }))
    fireEvent.change(cursor, { target: { value: '1500' } })
    await user.click(screen.getByRole('button', { name: 'キーを追加' }))
    expect(screen.getByRole('button', { name: '手と小道具・1500 ms' })).toHaveAttribute('aria-pressed', 'true')
    await user.selectOptions(screen.getByRole('combobox', { name: '手と小道具' }), 'none')
    expect(source).toHaveValue(exportMod(setKey(sample, 'hands', null, 1500, 'none')))

    await user.click(screen.getByRole('button', { name: 'キーを削除' }))
    expect(screen.queryByRole('button', { name: '手と小道具・1500 ms' })).toBeNull()
    expect(source).toHaveValue(exportMod(sample))
  })

  it('adds a key on a double-click at the held value and selects it', () => {
    const { container, cursor, source } = openStudio()
    const lane = container.querySelector('[data-track="expression"] .scene-studio-lane-inset')!
    vi.spyOn(lane, 'getBoundingClientRect').mockReturnValue(new DOMRect(90, 0, 600, 40))
    fireEvent.click(lane, { clientX: 342 })
    expect(source).toHaveValue(exportMod(sample))

    fireEvent.doubleClick(lane, { clientX: 342 })
    expect(cursor).toHaveValue('2500')
    expect(screen.getByRole('button', { name: '表情・2500 ms' })).toHaveAttribute('aria-pressed', 'true')
    expect(source).toHaveValue(exportMod(setKey(sample, 'expression', null, 2500, 'DOUBTFUL')))
  })

  it('adds only the missing lane at an off-grid time even inside a neighboring marker hitbox', () => {
    const { container, cursor, source } = openStudio()
    const move = (name: string, time: number) => {
      fireEvent.click(screen.getByRole('button', { name }))
      fireEvent.change(screen.getByRole('spinbutton', { name: '時刻（ms）' }), { target: { value: String(time) } })
      fireEvent.click(screen.getByRole('button', { name: '時刻を適用' }))
    }
    move('表情・2000 ms', 2503)
    move('手と小道具・2000 ms', 2575)

    const lane = container.querySelector<HTMLDivElement>('[data-track="hands"] .scene-studio-lane-inset')!
    vi.spyOn(lane, 'getBoundingClientRect').mockReturnValue(new DOMRect(90, 0, 1000, 40))
    lane.setPointerCapture = vi.fn()
    lane.hasPointerCapture = () => true
    lane.releasePointerCapture = vi.fn()
    const doubleClickMarker = (marker: HTMLElement, atMs: number) => {
      const pointer = { pointerId: 1, isPrimary: true, button: 0, clientX: 90 + atMs / 6 }
      fireEvent.pointerDown(marker, pointer)
      fireEvent.pointerUp(lane, pointer)
      fireEvent.doubleClick(lane, { clientX: pointer.clientX })
    }

    doubleClickMarker(screen.getByRole('button', { name: '手と小道具・2575 ms' }), 2503)
    expect(cursor).toHaveValue('2503')
    const movedExpression = setKey(sample, 'expression', 2000, 2503, 'DOUBTFUL')
    const movedHands = setKey(movedExpression, 'hands', 2000, 2575, 'think')
    const merged = setKey(movedHands, 'hands', null, 2503, 'book')
    expect(source).toHaveValue(exportMod(merged))
    const marker = screen.getByRole('button', { name: '手と小道具・2503 ms' })
    doubleClickMarker(marker, 2503)
    expect(source).toHaveValue(exportMod(merged))

    // The next grid point lies under the wide hitbox and is still insertable.
    doubleClickMarker(marker, 2400)
    expect(cursor).toHaveValue('2400')
    expect(source).toHaveValue(exportMod(setKey(merged, 'hands', null, 2400, 'book')))
  })

  it('uses the first click time if revealing a marker scrolls the zoomed lane', () => {
    const { container, source } = openStudio()
    const lane = container.querySelector<HTMLDivElement>('[data-track="expression"] .scene-studio-lane-inset')!
    let left = 90
    vi.spyOn(lane, 'getBoundingClientRect').mockImplementation(() => new DOMRect(left, 0, 1000, 40))
    lane.setPointerCapture = vi.fn()
    lane.hasPointerCapture = () => true
    lane.releasePointerCapture = vi.fn()

    const marker = screen.getByRole('button', { name: '表情・2000 ms' })
    const pointer = { pointerId: 1, isPrimary: true, button: 0, clientX: left + 2000 / 6 }
    fireEvent.pointerDown(marker, pointer)
    fireEvent.pointerUp(lane, pointer)
    left -= 40
    fireEvent.click(lane, { detail: 1, clientX: pointer.clientX })
    fireEvent.pointerDown(lane, pointer)
    fireEvent.pointerUp(lane, pointer)
    fireEvent.click(lane, { detail: 2, clientX: pointer.clientX })
    fireEvent.doubleClick(lane, { clientX: pointer.clientX })

    expect(source).toHaveValue(exportMod(sample))
  })

  it('uses the default value on an empty track and leaves the time group lane unchanged', () => {
    const { container, source } = openStudio()
    const bounds = new DOMRect(90, 0, 600, 40)
    const groupLane = container.querySelector('.scene-studio-groups .scene-studio-lane-inset')!
    vi.spyOn(groupLane, 'getBoundingClientRect').mockReturnValue(bounds)
    fireEvent.doubleClick(groupLane, { clientX: 290 })
    expect(source).toHaveValue(exportMod(sample))

    const neckLane = container.querySelector('[data-track="neck"] .scene-studio-lane-inset')!
    vi.spyOn(neckLane, 'getBoundingClientRect').mockReturnValue(bounds)
    fireEvent.doubleClick(neckLane, { clientX: 290 })
    expect(screen.getByRole('button', { name: '首のポーズ・2000 ms' })).toHaveAttribute('aria-pressed', 'true')
    expect(source).toHaveValue(exportMod(setKey(sample, 'neck', null, 2000, { yaw: 0, pitch: 0 })))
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
    const hands = screen.getByRole('button', { name: '手と小道具 トラック' })
    expect(hands).toHaveTextContent('考えるポーズ')
    expect(container.querySelector('.scene-studio-playback-head')).toBeNull()

    fireEvent.click(screen.getByRole('button', { name: 'WASM テスト再生' }))
    expect(hands).toHaveTextContent('指を立てる')
    expect(screen.getByRole('button', { name: '表情 トラック' })).toHaveTextContent('うれしい')
    expect(screen.getByRole('button', { name: '首のポーズ トラック' })).toHaveTextContent('未設定')
    expect(screen.getByRole('button', { name: 'エフェクト トラック' })).toHaveTextContent('ひらめき')
    expect(cursor).toHaveValue('2000')
    expect(container.querySelector('.scene-studio-playback-head')).toBeVisible()
    expect(screen.getByText('4.100 s')).toBeVisible()
  })

  it('opens both Scene MOD samples and restores in-progress edits when switching back', async () => {
    const user = userEvent.setup()
    const { cursor, source, copy } = openStudio()
    const picker = screen.getByRole('combobox', { name: 'サンプル' })
    await user.selectOptions(screen.getByRole('combobox', { name: '表情' }), 'SAD')
    fireEvent.change(screen.getByRole('spinbutton', { name: '時刻（ms）' }), { target: { value: '500' } })

    await user.selectOptions(picker, 'scene')
    expect(source).toHaveValue(exportMod(sceneSample))
    expect(cursor).toHaveValue('0')
    expect(screen.getByRole('button', { name: '手と小道具・500 ms' })).toBeVisible()

    await user.selectOptions(picker, 'heart')
    expect(source).toHaveValue(exportMod(heartSample))
    await user.click(screen.getByRole('button', { name: 'エフェクト・0 ms' }))
    expect(screen.getByRole('combobox', { name: 'エフェクト' })).toHaveValue('heart')

    await user.selectOptions(picker, 'reading')
    expect(screen.getByRole('combobox', { name: '表情' })).toHaveValue('SAD')
    expect(screen.getByRole('spinbutton', { name: '時刻（ms）' })).toHaveValue(500)
    expect(copy).toBeDisabled()
  })

  it('shows the active preset and offers mask assets only for scenes that use them', async () => {
    const user = userEvent.setup()
    const { cursor } = openStudio()
    const hands = screen.getByRole('button', { name: '手と小道具 トラック' })
    const assets = () => screen.queryByRole('link', { name: '小道具のマスク素材をダウンロード' })

    expect(assets()).toBeNull()
    await user.click(screen.getByRole('button', { name: '手と小道具・0 ms' }))
    const prop = screen.getByRole('combobox', { name: '手と小道具' })
    await user.selectOptions(prop, 'read-book')
    expect(hands).toHaveTextContent('本を読んでページをめくる')
    expect(assets()).toHaveAttribute('href', './hand-props.zip')
    expect(assets()).toHaveAttribute('download')

    fireEvent.change(cursor, { target: { value: '2000' } })
    expect(hands).toHaveTextContent('考えるポーズ')
    await user.selectOptions(prop, 'book')
    expect(assets()).toBeNull()
  })

  it('rejects prop edits that exceed the expanded Host cue limit', async () => {
    const user = userEvent.setup()
    const { source } = openStudio()
    const code = source.value
    vi.spyOn(sceneModel, 'setKey').mockImplementationOnce(() => {
      throw new sceneModel.SceneCueLimitError()
    })
    await user.click(screen.getByRole('button', { name: '手と小道具・4000 ms' }))
    const prop = screen.getByRole('combobox', { name: '手と小道具' })

    await user.selectOptions(prop, 'type-keyboard')

    expect(screen.getByRole('alert')).toHaveTextContent('256 個まで')
    expect(prop).toHaveValue('point')
    expect(source).toHaveValue(code)
  })

  it('edits each hand independently, and replacing a prop with free placement clears the prop', async () => {
    const user = userEvent.setup()
    const { source } = openStudio()
    await user.click(screen.getByRole('button', { name: '手と小道具・0 ms' }))
    await user.selectOptions(screen.getByRole('combobox', { name: '手と小道具' }), 'custom')

    const x = screen.getByRole('spinbutton', { name: '左手の X 座標' })
    expect(x).toHaveValue(96)
    expect(screen.getByRole('combobox', { name: '左手の向き' })).toHaveValue('45')
    fireEvent.change(x, { target: { value: '120' } })
    await user.selectOptions(screen.getByRole('combobox', { name: '左手の開き方' }), 'peace')
    await user.selectOptions(screen.getByRole('combobox', { name: '左手の向き' }), '90')
    const left = { shape: 'peace', pose: { position: { x: 120, y: 193 }, rotation: { r: Math.PI / 2 } } } as const
    const right = { shape: 'side-open', pose: { position: { x: 224, y: 193 }, rotation: { r: -Math.PI / 4 } } } as const
    expect(source).toHaveValue(exportMod(setKey(sample, 'hands', 0, 0, { left, right })))

    const rightVisible = screen.getByRole('checkbox', { name: '右手を表示' })
    await user.click(rightVisible)
    expect(screen.queryByRole('spinbutton', { name: '右手の X 座標' })).toBeNull()
    expect(source).toHaveValue(exportMod(setKey(sample, 'hands', 0, 0, { left })))
    await user.click(rightVisible)
    expect(source).toHaveValue(exportMod(setKey(sample, 'hands', 0, 0, { left, right })))
  })

  it('converts neck degrees for export and resets the selected key with the keyboard', async () => {
    const user = userEvent.setup()
    const { source } = openStudio()
    await user.click(screen.getByRole('button', { name: '首のポーズ トラック' }))
    await user.click(screen.getByRole('button', { name: 'キーを追加' }))

    fireEvent.change(screen.getByRole('spinbutton', { name: '首のヨー（度）' }), { target: { value: '45' } })
    fireEvent.change(screen.getByRole('slider', { name: '首のピッチ（度） スライダー' }), { target: { value: '-30' } })
    expect(source).toHaveValue(exportMod(setKey(sample, 'neck', null, 0, { yaw: Math.PI / 4, pitch: -Math.PI / 6 })))
    expect(screen.getByText(/機種の可動範囲/)).toBeVisible()

    screen.getByRole('button', { name: '首を正面に戻す' }).focus()
    await user.keyboard('{Enter}')
    expect(source).toHaveValue(exportMod(setKey(sample, 'neck', null, 0, { yaw: 0, pitch: 0 })))
  })

  it('restores the exact original neck pose after a sequentially typed number or partial sign is invalid', async () => {
    const user = userEvent.setup()
    const { source } = openStudio()
    await user.selectOptions(screen.getByRole('combobox', { name: 'サンプル' }), 'scene')
    await user.click(screen.getByRole('button', { name: '首のポーズ・500 ms' }))
    const yaw = screen.getByRole('spinbutton', { name: '首のヨー（度）' })
    const original = source.value

    await user.clear(yaw)
    await user.type(yaw, '200')
    expect(yaw).toHaveAttribute('aria-invalid', 'true')
    await user.tab()
    expect(yaw).toHaveValue(8.594)
    expect(source).toHaveValue(original)

    await user.clear(yaw)
    await user.type(yaw, '2')
    await user.clear(yaw)
    await user.type(yaw, '-')
    await user.tab()
    expect(yaw).toHaveValue(8.594)
    expect(source).toHaveValue(original)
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
