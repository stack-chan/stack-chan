import { act, fireEvent, render, screen, waitFor, within } from '@testing-library/react'
import userEvent from '@testing-library/user-event'
import { beforeEach, describe, expect, it, onTestFinished, vi } from 'vitest'

import { I18nProvider } from '@/app/i18n-provider'
import { maxCues } from '@/domain/scene/model'
import { draftStoragePrefix } from '@/services/scene-draft-storage'
import { exportMod, heartSample, moveCue, sample, sceneSample, setKey, type Draft } from './model'
import { SceneStudioPage } from './scene-studio-page'
import { clearTransfer, readSend, stageEdit, stageSend } from './scene-transfer'
import type { ScenePlayback } from './use-scene-playback'

vi.mock('./scene-preview', () => ({
  ScenePreview: ({
    playback,
    onPreparePlay,
    disabled,
  }: {
    playback: ScenePlayback
    onPreparePlay: () => Draft | null
    disabled: boolean
  }) => (
    <button
      type="button"
      disabled={disabled}
      onClick={() => {
        if (onPreparePlay()) playback.report(4100, true)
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
  }
}

function exportButton() {
  return screen.getByRole('button', { name: 'MOD 出力' })
}

function openExport() {
  fireEvent.click(exportButton())
  const dialog = within(screen.getByRole('dialog', { name: 'MOD コード' }))
  return {
    source: dialog.getByRole<HTMLTextAreaElement>('textbox', { name: 'MOD コード' }),
    copy: dialog.getByRole('button', { name: 'コードをコピー' }),
    assets: dialog.queryByRole('link', { name: '小道具のマスク素材をダウンロード' }),
    close: () => fireEvent.click(dialog.getByRole('button', { name: '閉じる' })),
  }
}

function expectCode(code: string) {
  const { source, close } = openExport()
  expect(source).toHaveValue(code)
  close()
}

function captureSceneTools() {
  type Tool = { name: string; execute: (input?: unknown, options?: { signal: AbortSignal }) => Promise<unknown> }
  const tools = new Map<string, Tool>()
  const registered = vi.fn((tool: Tool, { signal }: { signal: AbortSignal }) => {
    tools.set(tool.name, tool)
    signal.addEventListener('abort', () => tools.delete(tool.name), { once: true })
  })
  Object.defineProperty(document, 'modelContext', { configurable: true, value: { registerTool: registered } })
  onTestFinished(() => {
    Reflect.deleteProperty(document, 'modelContext')
  })
  const invoke = <T = unknown,>(name: string, input?: unknown, options?: { signal: AbortSignal }) =>
    tools.get('stackchan_scene_' + name)!.execute(input, options) as Promise<T>
  const read = () =>
    invoke<{ revision: string; name: string; draft: Draft; cursorMs: number; pending: boolean }>('read')
  return { tools, registered, invoke, read }
}

beforeEach(() => {
  window.history.replaceState(null, '', '/scene-studio/')
  clearTransfer()
  for (const key of Object.keys(localStorage)) {
    if (key.startsWith(draftStoragePrefix)) localStorage.removeItem(key)
  }
})

describe('Scene Studio', () => {
  it('exposes the open draft and groups tool edits into one in-memory Undo step', async () => {
    const { tools, registered, invoke, read } = captureSceneTools()
    const { container, unmount } = openStudio()
    await waitFor(() => expect(tools.size).toBe(7))
    const before = await read()
    expect(before).toMatchObject({ name: '', draft: sample, cursorMs: 0, pending: false })
    expect(await invoke('describe')).toMatchObject({
      revision: before.revision,
      catalogue: { tracks: { expression: {}, hands: {}, neck: {}, effect: {} } },
    })
    const operations = [
      { kind: 'rename', name: 'Tool scene' },
      { kind: 'move', track: 'expression', fromMs: 2000, toMs: 2500 },
      { kind: 'set', track: 'effect', atMs: 3000, value: 'heart' },
    ]
    const expected = setKey(setKey(sample, 'expression', 2000, 2500, 'DOUBTFUL'), 'effect', null, 3000, 'heart')
    await expect(
      invoke('edit', {
        expectedRevision: before.revision,
        operations: [...operations, { kind: 'resize', durationMs: 200 }],
      })
    ).rejects.toThrow(/operations\[3\]/)
    expect(await read()).toEqual(before)
    await act(async () => {
      const first = invoke('edit', { expectedRevision: before.revision, operations })
      const competing = invoke('edit', {
        expectedRevision: before.revision,
        operations: [{ kind: 'resize', durationMs: 9000 }],
      })
      await expect(competing).rejects.toThrow('Stale revision')
      expect(await first).toMatchObject({ name: 'Tool scene', draft: expected, canUndo: true })
    })
    const changed = await read()
    expect(changed.revision).not.toBe(before.revision)
    expect(await invoke('export')).toEqual({ revision: changed.revision, source: exportMod(expected) })
    expect(Object.keys(localStorage).some((key) => key.startsWith(draftStoragePrefix))).toBe(false)
    expect(readSend()).toBeNull()

    const undo = container.querySelector<HTMLButtonElement>('[aria-keyshortcuts="Control+Z Meta+Z"]')!
    fireEvent.click(undo)
    expect(await read()).toMatchObject({ name: '', draft: sample, canUndo: false, canRedo: true })
    expect((await read()).revision).not.toBe(before.revision)
    expect(registered).toHaveBeenCalledTimes(7)

    const closedRead = tools.get('stackchan_scene_read')!
    unmount()
    expect(tools.size).toBe(0)
    await expect(closedRead.execute()).rejects.toThrow('Scene Studio closed')
  })

  it('keeps pending inputs and cancelled calls out of the tool transaction', async () => {
    const { tools, invoke, read } = captureSceneTools()
    const { container, cursor } = openStudio()
    await waitFor(() => expect(tools.size).toBe(7))
    const before = await read()
    const length = container.querySelector<HTMLInputElement>('.scene-studio-length')!
    fireEvent.change(length, { target: { value: '9000' } })
    const edit = { expectedRevision: before.revision, operations: [{ kind: 'rename', name: 'Pending' }] }
    await expect(invoke('edit', edit)).rejects.toThrow('pending Scene Studio input')
    await expect(invoke('seek', { atMs: 3000 })).rejects.toThrow('pending Scene Studio input')
    await expect(invoke('export')).rejects.toThrow('pending Scene Studio input')
    await expect(invoke('play')).rejects.toThrow('pending Scene Studio input')
    expect(await read()).toMatchObject({ draft: sample, pending: true, cursorMs: 0 })
    expect(length).toHaveValue(9000)
    expect(cursor).toHaveValue('0')

    fireEvent.change(length, { target: { value: String(sample.durationMs) } })
    await expect(invoke('edit', edit, { signal: AbortSignal.abort() })).rejects.toThrow('Request cancelled')
    await expect(invoke('seek', { atMs: sample.durationMs + 1 })).rejects.toThrow('whole millisecond')
    await act(async () => {
      expect(await invoke('seek', { atMs: sample.durationMs })).toEqual({ atMs: sample.durationMs })
    })
    expect(cursor).toHaveValue(String(sample.durationMs))
    expect(await read()).toMatchObject({ revision: before.revision, draft: sample, pending: false })
  })

  it('omits tool registration when the requested scene cannot be opened', () => {
    const { registered } = captureSceneTools()
    window.history.replaceState(null, '', '?scene=edit')
    renderStudio()
    expect(screen.getByRole('alert')).toBeVisible()
    expect(registered).not.toHaveBeenCalled()
  })

  it('guards a pose number with raw input even before that input changes a key', async () => {
    const { tools, read, invoke } = captureSceneTools()
    const { container } = openStudio()
    await waitFor(() => expect(tools.size).toBe(7))
    const picker = container.querySelector<HTMLSelectElement>('.scene-studio-samples select')!
    fireEvent.change(picker, { target: { value: 'scene' } })
    fireEvent.click(container.querySelector('[data-track="neck"][data-at-ms="500"]')!)
    const yaw = container.querySelector<HTMLInputElement>('.scene-studio-neck-axis input[type="number"]')!
    const before = await read()
    fireEvent.focus(yaw)
    fireEvent.change(yaw, { target: { value: '200' } })
    expect(yaw).toBeInvalid()
    expect(await read()).toMatchObject({ draft: sceneSample, revision: before.revision, pending: true })
    await expect(invoke('seek', { atMs: 0 })).rejects.toThrow('pending Scene Studio input')
    fireEvent.blur(yaw)
    expect(await read()).toMatchObject({ draft: sceneSample, revision: before.revision, pending: false })

    // Merely focusing a field does not open an edit. If a tool changes the key,
    // Escape must restore that new value after the user starts typing.
    fireEvent.focus(yaw)
    const next = { ...sceneSample.cues[1].neck!, yaw: 0.5 }
    await act(async () => {
      await invoke('edit', {
        expectedRevision: before.revision,
        operations: [{ kind: 'set', track: 'neck', atMs: 500, value: next }],
      })
    })
    fireEvent.change(yaw, { target: { value: '20' } })
    fireEvent.keyDown(yaw, { key: 'Escape' })
    expect((await read()).draft.cues[1].neck).toEqual(next)
  })

  it('blocks an invalid time and sends the named draft with the Blockly handoff query after applying a valid time', () => {
    openStudio()
    fireEvent.change(screen.getByRole('textbox', { name: 'シーン名' }), { target: { value: ' 読書 ' } })
    fireEvent.click(screen.getByRole('button', { name: '時刻グループ 2000 ms' }))
    const time = screen.getByRole('spinbutton', { name: '時刻（ms）' })
    fireEvent.change(time, { target: { value: '0' } })
    const send = screen.getByRole('button', { name: 'ブロックエディターに送る' })
    const form = send.closest('form')!
    expect(send).toBeDisabled()
    expect(fireEvent.submit(form)).toBe(false)
    expect(readSend()).toBeNull()

    fireEvent.change(time, { target: { value: '2500' } })
    fireEvent.click(screen.getByRole('button', { name: '時刻を適用' }))
    expect(send).toBeEnabled()
    expect(fireEvent.submit(form)).toBe(true)
    expect(new URL(form.action).pathname).toBe('/editor/')
    expect(Array.from(new FormData(form))).toEqual([['scene', 'send']])
    expect(readSend()).toMatchObject({
      name: '読書',
      draft: moveCue(sample, 2000, 2500),
      edit: null,
      source: { scope: { kind: 'sample', sampleId: 'reading' } },
    })
  })

  it('preserves the original scene ID and project when updating a received draft', () => {
    const original = { id: 'scene-reading', name: '元のシーン', draft: moveCue(sample, 2000, 2500) }
    stageEdit('project-reading', original)
    window.history.replaceState(null, '', '?scene=edit')
    openStudio()
    const name = screen.getByRole('textbox', { name: 'シーン名' })
    expect(name).toHaveValue(original.name)
    expectCode(exportMod(original.draft))
    expect(screen.queryByRole('combobox', { name: 'サンプル' })).not.toBeInTheDocument()
    expect(screen.queryByRole('button', { name: '新しいシーンとして送る' })).not.toBeInTheDocument()
    expect(screen.getByRole('link', { name: 'ブロックエディターに戻る' })).toHaveAttribute('href', '../editor/')

    fireEvent.change(name, { target: { value: '更新したシーン' } })
    fireEvent.click(screen.getByRole('button', { name: '表情・2500 ms' }))
    fireEvent.change(screen.getByRole('combobox', { name: '表情' }), { target: { value: 'HAPPY' } })
    const form = screen.getByRole('button', { name: 'シーンを更新' }).closest('form')!
    expect(fireEvent.submit(form)).toBe(true)
    expect(readSend()).toMatchObject({
      name: '更新したシーン',
      draft: setKey(original.draft, 'expression', 2500, 2500, 'HAPPY'),
      edit: { projectId: 'project-reading', scene: original },
      projectId: 'project-reading',
      source: { scope: { kind: 'project', projectId: 'project-reading', sceneId: original.id } },
    })
  })

  it('reopens a pending draft and keeps it after a validation or staging failure', () => {
    const pending = { name: '試し読み', draft: moveCue(sample, 2000, 2500), edit: null }
    stageSend(pending.name, pending.draft, pending.edit)
    window.history.replaceState(null, '', '?scene=retry')
    openStudio()
    const name = screen.getByRole('textbox', { name: 'シーン名' })
    const form = screen.getByRole('button', { name: 'ブロックエディターに送る' }).closest('form')!
    expect(name).toHaveValue(pending.name)
    expectCode(exportMod(pending.draft))

    fireEvent.change(name, { target: { value: ' '.repeat(65) } })
    expect(fireEvent.submit(form)).toBe(false)
    expect(name).toBeInvalid()
    expect(name).toHaveFocus()
    expect(screen.getByRole('alert')).toHaveTextContent('シーン名は 1〜64 文字で入力してください。')
    fireEvent.change(name, { target: { value: '下読み' } })

    const setItem = Storage.prototype.setItem
    const storage = vi.spyOn(Storage.prototype, 'setItem').mockImplementation(function (this: Storage, key, value) {
      if (this === window.sessionStorage) throw new Error('Session storage unavailable')
      setItem.call(this, key, value)
    })
    expect(fireEvent.submit(form)).toBe(false)
    storage.mockRestore()
    expect(readSend()).toEqual(pending)
    expect(name).toHaveValue('下読み')
    expect(screen.getByRole('alert')).toHaveTextContent('シーンを送信できませんでした。')
    expect(fireEvent.submit(form)).toBe(true)
    expect(readSend()).toMatchObject({ ...pending, name: '下読み' })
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
    openStudio()
    expectCode(exportMod(draft))

    fireEvent.change(screen.getByRole('textbox', { name: 'シーン名' }), { target: { value: '読書の別テイク' } })
    const sendAsNew = screen.getByRole('button', { name: '新しいシーンとして送る' })
    const form = sendAsNew.closest('form')!
    expect(fireEvent.submit(form)).toBe(true)
    expect(readSend()).toMatchObject({ name: '読書の別テイク', draft, edit, projectId: 'project-reading' })
    expect(fireEvent(form, new SubmitEvent('submit', { bubbles: true, cancelable: true, submitter: sendAsNew }))).toBe(
      true
    )
    expect(readSend()).toMatchObject({ name: '読書の別テイク', draft, edit: null, projectId: 'project-reading' })
  })

  it('moves an entire time group, then edits and moves a single track key', async () => {
    const user = userEvent.setup()
    const writeText = vi.spyOn(navigator.clipboard, 'writeText')
    const { cursor } = openStudio()

    await user.click(screen.getByRole('button', { name: '時刻グループ 2000 ms' }))
    const time = screen.getByRole('spinbutton', { name: '時刻（ms）' })
    fireEvent.change(time, { target: { value: '2500' } })
    expect(exportButton()).toBeEnabled()
    expect(screen.queryByRole('dialog')).not.toBeInTheDocument()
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
    const { source, copy } = openExport()
    expect(source).toHaveValue(expected)
    await user.click(copy)
    expect(writeText).toHaveBeenCalledWith(expected)
    expect(screen.getByText('コードをコピーしました。')).toBeVisible()
  })

  it('adds a track key at the cursor and deletes it without changing other tracks', async () => {
    const user = userEvent.setup()
    const { cursor } = openStudio()
    await user.click(screen.getByRole('button', { name: '手と小道具 トラック' }))
    fireEvent.change(cursor, { target: { value: '1500' } })
    await user.click(screen.getByRole('button', { name: 'キーを追加' }))
    expect(screen.getByRole('button', { name: '手と小道具・1500 ms' })).toHaveAttribute('aria-pressed', 'true')
    await user.selectOptions(screen.getByRole('combobox', { name: '手と小道具' }), 'none')
    expectCode(exportMod(setKey(sample, 'hands', null, 1500, 'none')))

    await user.click(screen.getByRole('button', { name: 'キーを削除' }))
    expect(screen.queryByRole('button', { name: '手と小道具・1500 ms' })).toBeNull()
    expectCode(exportMod(sample))
  })

  it('adds a key on a double-click at the held value and selects it', () => {
    const { container, cursor } = openStudio()
    const lane = container.querySelector('[data-track="expression"] .scene-studio-lane-inset')!
    vi.spyOn(lane, 'getBoundingClientRect').mockReturnValue(new DOMRect(90, 0, 600, 40))
    fireEvent.click(lane, { clientX: 342 })
    expectCode(exportMod(sample))

    fireEvent.doubleClick(lane, { clientX: 342 })
    expect(cursor).toHaveValue('2500')
    expect(screen.getByRole('button', { name: '表情・2500 ms' })).toHaveAttribute('aria-pressed', 'true')
    expectCode(exportMod(setKey(sample, 'expression', null, 2500, 'DOUBTFUL')))
  })

  it('adds only the missing lane at an off-grid time even inside a neighboring marker hitbox', () => {
    const { container, cursor } = openStudio()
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
    expectCode(exportMod(merged))
    const marker = screen.getByRole('button', { name: '手と小道具・2503 ms' })
    doubleClickMarker(marker, 2503)
    expectCode(exportMod(merged))

    // The next grid point lies under the wide hitbox and is still insertable.
    doubleClickMarker(marker, 2400)
    expect(cursor).toHaveValue('2400')
    expectCode(exportMod(setKey(merged, 'hands', null, 2400, 'book')))
  })

  it('uses the first click time if revealing a marker scrolls the zoomed lane', () => {
    const { container } = openStudio()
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

    expectCode(exportMod(sample))
  })

  it('uses the default value on an empty track and leaves the time group lane unchanged', () => {
    const { container } = openStudio()
    const bounds = new DOMRect(90, 0, 600, 40)
    const groupLane = container.querySelector('.scene-studio-groups .scene-studio-lane-inset')!
    vi.spyOn(groupLane, 'getBoundingClientRect').mockReturnValue(bounds)
    fireEvent.doubleClick(groupLane, { clientX: 290 })
    expectCode(exportMod(sample))

    const neckLane = container.querySelector('[data-track="neck"] .scene-studio-lane-inset')!
    vi.spyOn(neckLane, 'getBoundingClientRect').mockReturnValue(bounds)
    fireEvent.doubleClick(neckLane, { clientX: 290 })
    expect(screen.getByRole('button', { name: '首のポーズ・2000 ms' })).toHaveAttribute('aria-pressed', 'true')
    expectCode(exportMod(setKey(sample, 'neck', null, 2000, { yaw: 0, pitch: 0 })))
  })

  it('rejects invalid times and shrinking the timeline past a key', () => {
    openStudio()
    fireEvent.click(screen.getByRole('button', { name: '表情・2000 ms' }))
    const time = screen.getByRole('spinbutton', { name: '時刻（ms）' })
    const apply = screen.getByRole('button', { name: '時刻を適用' })
    for (const invalid of ['', '3000.5', '0', '6000']) {
      fireEvent.change(time, { target: { value: invalid } })
      fireEvent.click(apply)
      expect(screen.getByRole('alert')).toHaveTextContent('0〜5999')
      expect(exportButton()).toBeDisabled()
      expect(screen.getByRole('button', { name: 'WASM テスト再生' })).toBeDisabled()
      fireEvent.click(exportButton())
      expect(screen.queryByRole('dialog', { name: 'MOD コード' })).not.toBeInTheDocument()
    }

    fireEvent.change(time, { target: { value: '5999' } })
    fireEvent.click(apply)
    expect(screen.getByRole('button', { name: '表情・5999 ms' })).toBeVisible()
    const duration = screen.getByRole('spinbutton', { name: '長さ（ms）' })
    fireEvent.change(duration, { target: { value: '5999' } })
    fireEvent.click(screen.getByRole('button', { name: '長さを適用' }))
    expect(screen.getByRole('alert')).toHaveTextContent('最後のキーより後')
    expect(exportButton()).toBeDisabled()
    fireEvent.change(duration, { target: { value: '7000' } })
    fireEvent.click(screen.getByRole('button', { name: '長さを適用' }))
    expect(screen.queryByRole('alert')).toBeNull()
    expect(exportButton()).toBeEnabled()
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

  it('opens both Scene MOD samples and retains committed edits when switching back', async () => {
    const user = userEvent.setup()
    const { cursor } = openStudio()
    const picker = screen.getByRole('combobox', { name: 'サンプル' })
    await user.selectOptions(screen.getByRole('combobox', { name: '表情' }), 'SAD')
    fireEvent.change(screen.getByRole('spinbutton', { name: '時刻（ms）' }), { target: { value: '500' } })

    await user.selectOptions(picker, 'scene')
    expectCode(exportMod(sceneSample))
    expect(cursor).toHaveValue('0')
    expect(screen.getByRole('button', { name: '手と小道具・500 ms' })).toBeVisible()

    await user.selectOptions(picker, 'heart')
    expectCode(exportMod(heartSample))
    await user.click(screen.getByRole('button', { name: 'エフェクト・0 ms' }))
    expect(screen.getByRole('combobox', { name: 'エフェクト' })).toHaveValue('heart')

    await user.selectOptions(picker, 'reading')
    expect(screen.getByRole('combobox', { name: '表情' })).toHaveValue('SAD')
    expect(screen.getByRole('spinbutton', { name: '時刻（ms）' })).toHaveValue(500)
    expect(cursor).toHaveValue('500')
    expectCode(exportMod(setKey(sample, 'expression', 0, 500, 'SAD')))
  })

  it('shows the active preset and offers mask assets only for scenes that use them', async () => {
    const user = userEvent.setup()
    const { cursor } = openStudio()
    const hands = screen.getByRole('button', { name: '手と小道具 トラック' })
    const initial = openExport()
    expect(initial.assets).toBeNull()
    initial.close()
    await user.click(screen.getByRole('button', { name: '手と小道具・0 ms' }))
    const prop = screen.getByRole('combobox', { name: '手と小道具' })
    await user.selectOptions(prop, 'read-book')
    expect(hands).toHaveTextContent('本を読んでページをめくる')
    const withAssets = openExport()
    expect(withAssets.assets).toHaveAttribute('href', './hand-props.zip')
    expect(withAssets.assets).toHaveAttribute('download')
    withAssets.close()

    fireEvent.change(cursor, { target: { value: '2000' } })
    expect(hands).toHaveTextContent('考えるポーズ')
    await user.selectOptions(prop, 'book')
    const withoutAssets = openExport()
    expect(withoutAssets.assets).toBeNull()
    withoutAssets.close()
  })

  it('rejects prop edits that exceed the expanded Host cue limit', () => {
    const draft: Draft = {
      durationMs: 6000,
      cues: [
        { atMs: 0, hands: 'point' },
        ...Array.from({ length: maxCues - 1 }, (_, index) => ({ atMs: 1000 + index, effect: null })),
      ],
    }
    stageEdit('project-reading', { id: 'scene-reading', name: '元のシーン', draft })
    window.history.replaceState(null, '', '?scene=edit')
    openStudio()
    fireEvent.click(screen.getByRole('button', { name: '手と小道具・0 ms' }))
    const prop = screen.getByRole('combobox', { name: '手と小道具' })

    fireEvent.change(prop, { target: { value: 'type-keyboard' } })

    expect(screen.getByRole('alert')).toHaveTextContent(`${maxCues} 個まで`)
    expect(prop).toHaveValue('point')
    expectCode(exportMod(draft))
  })

  it('edits each hand independently, and replacing a prop with free placement clears the prop', async () => {
    const user = userEvent.setup()
    openStudio()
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
    expectCode(exportMod(setKey(sample, 'hands', 0, 0, { left, right })))

    const rightVisible = screen.getByRole('checkbox', { name: '右手を表示' })
    await user.click(rightVisible)
    expect(screen.queryByRole('spinbutton', { name: '右手の X 座標' })).toBeNull()
    expectCode(exportMod(setKey(sample, 'hands', 0, 0, { left })))
    await user.click(rightVisible)
    expectCode(exportMod(setKey(sample, 'hands', 0, 0, { left, right })))
  })

  it('converts neck degrees for export and resets the selected key with the keyboard', async () => {
    const user = userEvent.setup()
    openStudio()
    await user.click(screen.getByRole('button', { name: '首のポーズ トラック' }))
    await user.click(screen.getByRole('button', { name: 'キーを追加' }))

    fireEvent.change(screen.getByRole('spinbutton', { name: '首のヨー（度）' }), { target: { value: '45' } })
    fireEvent.change(screen.getByRole('slider', { name: '首のピッチ（度） スライダー' }), { target: { value: '-30' } })
    const neckExport = openExport()
    expect(neckExport.source).toHaveValue(
      exportMod(setKey(sample, 'neck', null, 0, { yaw: Math.PI / 4, pitch: -Math.PI / 6 }))
    )
    expect(screen.getByText(/機種の可動範囲/)).toBeVisible()
    neckExport.close()

    screen.getByRole('button', { name: '首を正面に戻す' }).focus()
    await user.keyboard('{Enter}')
    expectCode(exportMod(setKey(sample, 'neck', null, 0, { yaw: 0, pitch: 0 })))
  })

  it('restores the exact original neck pose after a sequentially typed number or partial sign is invalid', async () => {
    const user = userEvent.setup()
    openStudio()
    await user.selectOptions(screen.getByRole('combobox', { name: 'サンプル' }), 'scene')
    await user.click(screen.getByRole('button', { name: '首のポーズ・500 ms' }))
    const yaw = screen.getByRole('spinbutton', { name: '首のヨー（度）' })
    const original = exportMod(sceneSample)
    expectCode(original)

    await user.clear(yaw)
    await user.type(yaw, '200')
    expect(yaw).toHaveAttribute('aria-invalid', 'true')
    await user.tab()
    expect(yaw).toHaveValue(8.594)
    expectCode(original)

    await user.clear(yaw)
    await user.type(yaw, '2')
    await user.clear(yaw)
    await user.type(yaw, '-')
    await user.tab()
    expect(yaw).toHaveValue(8.594)
    expectCode(original)
  })

  it('commits a pending key time without interrupting a numeric pose edit', async () => {
    const user = userEvent.setup()
    openStudio()
    await user.click(screen.getByRole('button', { name: '首のポーズ トラック' }))
    await user.click(screen.getByRole('button', { name: 'キーを追加' }))
    fireEvent.change(screen.getByRole('spinbutton', { name: '時刻（ms）' }), { target: { value: '1500' } })
    const yaw = screen.getByRole('spinbutton', { name: '首のヨー（度）' })

    await user.clear(yaw)
    await user.type(yaw, '20', { skipClick: true })

    expect(yaw).toHaveFocus()
    expect(yaw).toHaveValue(20)
    expect(screen.getByRole('button', { name: '首のポーズ・1500 ms' })).toHaveAttribute('aria-pressed', 'true')
    expectCode(exportMod(setKey(sample, 'neck', null, 1500, { yaw: (20 * Math.PI) / 180, pitch: 0 })))

    fireEvent.click(screen.getByRole('button', { name: '元に戻す' }))
    expectCode(exportMod(setKey(sample, 'neck', null, 1500, { yaw: 0, pitch: 0 })))
    fireEvent.click(screen.getByRole('button', { name: 'やり直す' }))
    expectCode(exportMod(setKey(sample, 'neck', null, 1500, { yaw: (20 * Math.PI) / 180, pitch: 0 })))
  })

  it('rolls back an invalid numeric pose before dragging its key and preserves it through undo', async () => {
    const user = userEvent.setup()
    const { container } = openStudio()
    await user.selectOptions(screen.getByRole('combobox', { name: 'サンプル' }), 'scene')
    const marker = screen.getByRole('button', { name: '首のポーズ・500 ms' })
    await user.click(marker)
    const yaw = screen.getByRole('spinbutton', { name: '首のヨー（度）' })
    await user.clear(yaw)
    await user.type(yaw, '200')
    expect(yaw).toHaveAttribute('aria-invalid', 'true')
    expect(yaw).toHaveFocus()

    const lane = container.querySelector<HTMLDivElement>('[data-track="neck"] .scene-studio-lane-inset')!
    vi.spyOn(lane, 'getBoundingClientRect').mockReturnValue(new DOMRect(90, 0, 1600, 40))
    lane.setPointerCapture = vi.fn()
    lane.hasPointerCapture = () => true
    lane.releasePointerCapture = vi.fn()
    const pointer = { pointerId: 1, isPrimary: true, button: 0, clientX: 590 }
    fireEvent.pointerDown(marker, pointer)
    fireEvent.pointerMove(lane, { ...pointer, clientX: 1090 })
    fireEvent.pointerUp(lane, { ...pointer, clientX: 1090 })

    expect(screen.getByRole('button', { name: '首のポーズ・1000 ms' })).toHaveAttribute('aria-pressed', 'true')
    expect(screen.queryByRole('button', { name: '首のポーズ・500 ms' })).not.toBeInTheDocument()
    expectCode(exportMod(setKey(sceneSample, 'neck', 500, 1000, { yaw: 0.15, pitch: -0.35 })))

    fireEvent.click(screen.getByRole('button', { name: '元に戻す' }))
    expectCode(exportMod(sceneSample))
    expect(screen.getByRole('button', { name: '元に戻す' })).toBeDisabled()
  })

  it('selects the visible MOD source for manual copy if clipboard access fails', async () => {
    const user = userEvent.setup()
    vi.spyOn(navigator.clipboard, 'writeText').mockRejectedValue(new Error('Clipboard unavailable'))
    openStudio()
    const { source, copy } = openExport()

    await user.click(copy)

    expect(screen.getByText('選択したコードを手動でコピーしてください。')).toBeVisible()
    expect(source).toHaveFocus()
    expect(source.selectionStart).toBe(0)
    expect(source.selectionEnd).toBe(source.value.length)
  })
})
