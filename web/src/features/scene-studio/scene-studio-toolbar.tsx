import { ArrowUpRight, CornerUpLeft, Redo2, Save, Undo2 } from 'lucide-react'
import { useEffect, useRef, useState, type FormEvent } from 'react'

import { useI18n } from '@/app/i18n-provider'
import {
  AlertDialog,
  AlertDialogAction,
  AlertDialogCancel,
  AlertDialogContent,
  AlertDialogDescription,
  AlertDialogFooter,
  AlertDialogHeader,
  AlertDialogTitle,
  AlertDialogTrigger,
} from '@/components/ui/alert-dialog'
import { Button, buttonVariants } from '@/components/ui/button'
import { Dialog, DialogContent, DialogDescription, DialogTitle, DialogTrigger } from '@/components/ui/dialog'

import { SceneExportDialog } from './scene-export-dialog'
import { samples, type ReceivedScene, type useSceneDocument } from './use-scene-document'

type SceneDocument = ReturnType<typeof useSceneDocument>

const sampleLabels = {
  reading: '本を読む → 考える → ひらめく',
  scene: 'Scene MOD：考える → ひらめく',
  heart: '01-scene：ハート',
} satisfies Record<(typeof samples)[number]['id'], string>

function ConfirmDiscard({ current, onConfirm }: { current?: boolean; onConfirm: () => void }) {
  const { t } = useI18n()
  const label = t(current ? '変更を破棄' : '下書きを削除')
  return (
    <AlertDialog>
      <AlertDialogTrigger render={<Button type="button" size="sm" variant="destructive" />}>{label}</AlertDialogTrigger>
      <AlertDialogContent>
        <AlertDialogHeader>
          <AlertDialogTitle>{label}</AlertDialogTitle>
          <AlertDialogDescription>
            {t(current ? '最後に開いた状態に戻しますか？' : '下書きを削除しますか？')}
          </AlertDialogDescription>
        </AlertDialogHeader>
        <AlertDialogFooter>
          <AlertDialogCancel>{t('キャンセル')}</AlertDialogCancel>
          <AlertDialogAction variant="destructive" onClick={onConfirm}>
            {label}
          </AlertDialogAction>
        </AlertDialogFooter>
      </AlertDialogContent>
    </AlertDialog>
  )
}

function DraftDialog({ scene, onRestore }: { scene: SceneDocument; onRestore: () => void }) {
  const { locale, t } = useI18n()
  const [open, setOpen] = useState(false)
  const { availableDrafts, draftStatus, isDirty, hasUnappliedDraft, pendingValid } = scene
  return (
    <Dialog open={open} onOpenChange={setOpen}>
      <DialogTrigger
        render={
          <Button
            type="button"
            variant="outline"
            aria-label={t('下書き')}
            aria-description={
              availableDrafts.length ? t('復元できる下書き {count} 件', { count: availableDrafts.length }) : undefined
            }
          />
        }
      >
        <Save aria-hidden="true" />
        {t('下書き')}
        {availableDrafts.length > 0 && (
          <span className="scene-studio-recovery-count" aria-hidden="true">
            {availableDrafts.length}
          </span>
        )}
      </DialogTrigger>
      <DialogContent className="scene-studio-dialog sm:max-w-lg" closeLabel={t('閉じる')}>
        <DialogTitle>{t('下書き')}</DialogTitle>
        <DialogDescription>{t('このブラウザーに保存されます。')}</DialogDescription>
        {(!pendingValid || draftStatus === 'unavailable') && (
          <p className={draftStatus === 'unavailable' ? 'scene-studio-error' : 'scene-studio-help'}>
            {t(
              draftStatus === 'unavailable'
                ? '下書きを利用できません。'
                : '時刻と長さの変更を適用するか取り消してください。'
            )}
          </p>
        )}
        <div className="scene-studio-draft-actions">
          <Button type="button" disabled={!pendingValid} onClick={() => scene.saveDraft()}>
            {t('下書きを保存')}
          </Button>
          {(scene.hasLocalChanges || hasUnappliedDraft) && (
            <ConfirmDiscard current onConfirm={() => scene.discardDraft()} />
          )}
          <span className="scene-studio-help" aria-live="polite">
            {draftStatus === 'saved' && !isDirty && t('下書き保存済み')}
          </span>
        </div>
        {availableDrafts.length === 0 ? (
          <p className="scene-studio-help">{t('保存した下書きはありません。')}</p>
        ) : (
          <ul className="scene-studio-draft-list">
            {availableDrafts.map((entry) => (
              <li key={entry.id}>
                <div>
                  <strong>{entry.name || t('無題')}</strong>
                  <time dateTime={new Date(entry.updatedAt).toISOString()}>
                    {new Intl.DateTimeFormat(locale, { dateStyle: 'medium', timeStyle: 'short' }).format(
                      entry.updatedAt
                    )}
                  </time>
                  {entry.stale && <p className="scene-studio-help">{t('元のシーンが更新されています。')}</p>}
                </div>
                <div className="scene-studio-draft-actions">
                  <Button
                    type="button"
                    size="sm"
                    variant="outline"
                    onClick={() => {
                      const restored = entry.stale ? scene.recoverDraftAsNew(entry.id) : scene.restoreDraft(entry.id)
                      if (restored) {
                        onRestore()
                        setOpen(false)
                      }
                    }}
                  >
                    {t(entry.stale ? '新しいシーンとして復元' : '下書きを復元')}
                  </Button>
                  <ConfirmDiscard onConfirm={() => scene.discardDraft(entry.id)} />
                </div>
              </li>
            ))}
          </ul>
        )}
      </DialogContent>
    </Dialog>
  )
}

export function SceneStudioToolbar({ scene, received }: { scene: SceneDocument; received: ReceivedScene | null }) {
  const { t } = useI18n()
  const { undo, redo, canUndo, canRedo } = scene
  const [sendError, setSendError] = useState<'name' | 'storage' | null>(null)
  const nameInput = useRef<HTMLInputElement>(null)

  useEffect(() => {
    function onKeyDown(event: KeyboardEvent) {
      const target = event.target
      if (
        event.defaultPrevented ||
        !(event.ctrlKey || event.metaKey) ||
        event.altKey ||
        (target instanceof HTMLElement &&
          (target.isContentEditable ||
            target.closest('input, select, textarea, [role="dialog"], [role="alertdialog"]')))
      )
        return

      const key = event.key.toLowerCase()
      if (key === 'z' || (key === 'y' && !event.shiftKey)) {
        event.preventDefault()
        if (key === 'y' || event.shiftKey) redo()
        else undo()
      }
    }
    window.addEventListener('keydown', onKeyDown)
    return () => window.removeEventListener('keydown', onKeyDown)
  }, [redo, undo])

  function send(event: FormEvent<HTMLFormElement>) {
    const submitter = (event.nativeEvent as SubmitEvent).submitter
    const asNew = submitter instanceof HTMLButtonElement && submitter.value === 'new'
    const result = scene.sendScene(asNew)
    if (result.ok) {
      setSendError(null)
      return
    }
    event.preventDefault()
    if (result.reason === 'pending') return
    setSendError(result.reason)
    if (result.reason === 'name') nameInput.current?.focus()
  }

  const status = scene.hasUnappliedDraft || scene.isDirty ? 'dirty' : scene.draftStatus === 'saved' ? 'saved' : 'clean'
  return (
    <form className="scene-studio-commandbar" action="../editor/" method="get" onSubmit={send}>
      <input type="hidden" name="scene" value="send" />
      <div className="scene-studio-identity">
        <h1>Scene Studio</h1>
        <label className="scene-studio-field scene-studio-name">
          <span className="sr-only">{t('シーン名')}</span>
          <input
            ref={nameInput}
            value={scene.name}
            placeholder={t('シーン名')}
            aria-invalid={sendError === 'name'}
            aria-describedby={sendError === 'name' ? 'scene-studio-transfer-error' : undefined}
            onBlur={scene.finishNameEdit}
            onChange={(event) => {
              scene.setName(event.currentTarget.value)
              setSendError(null)
            }}
          />
        </label>
        {!received && (
          <label className="scene-studio-field scene-studio-samples">
            <span>{t('サンプル')}</span>
            <select
              value={scene.sampleId}
              onChange={(event) => {
                if (scene.changeSample(event.currentTarget.value)) setSendError(null)
              }}
            >
              {samples.map(({ id }) => (
                <option key={id} value={id}>
                  {t(sampleLabels[id])}
                </option>
              ))}
            </select>
          </label>
        )}
        <span className="scene-studio-draft-status" data-status={status} aria-live="polite">
          {t(status === 'saved' ? '下書き保存済み' : status === 'dirty' ? '未保存' : '変更なし')}
        </span>
      </div>
      <div className="scene-studio-commands">
        <div className="scene-studio-history">
          <Button
            type="button"
            size="icon"
            variant="ghost"
            aria-label={t('元に戻す')}
            aria-keyshortcuts="Control+Z Meta+Z"
            title={t('元に戻す')}
            disabled={!canUndo}
            onClick={() => undo()}
          >
            <Undo2 aria-hidden="true" />
          </Button>
          <Button
            type="button"
            size="icon"
            variant="ghost"
            aria-label={t('やり直す')}
            aria-keyshortcuts="Control+Shift+Z Meta+Shift+Z Control+Y Meta+Y"
            title={t('やり直す')}
            disabled={!canRedo}
            onClick={() => redo()}
          >
            <Redo2 aria-hidden="true" />
          </Button>
        </div>
        <DraftDialog scene={scene} onRestore={() => setSendError(null)} />
        <SceneExportDialog
          draft={scene.draft}
          disabled={!scene.pendingValid}
          onPrepare={() => scene.commitPending() !== null}
        />
        {received && (
          <a
            className={buttonVariants({ variant: 'ghost', size: 'icon' })}
            href="../editor/"
            aria-label={t('ブロックエディターに戻る')}
            title={t('ブロックエディターに戻る')}
          >
            <CornerUpLeft aria-hidden="true" />
          </a>
        )}
        <Button type="submit" disabled={!scene.pendingValid} className="scene-studio-send">
          {t(scene.canUpdateOriginal ? 'シーンを更新' : 'ブロックエディターに送る')}
          <ArrowUpRight aria-hidden="true" />
        </Button>
        {received?.mode === 'retry' && scene.canUpdateOriginal && (
          <Button type="submit" value="new" variant="outline" disabled={!scene.pendingValid}>
            {t('新しいシーンとして送る')}
          </Button>
        )}
      </div>
      {sendError && (
        <p id="scene-studio-transfer-error" role="alert" className="scene-studio-error">
          {t(
            sendError === 'name'
              ? 'シーン名は 1〜64 文字で入力してください。'
              : 'シーンを送信できませんでした。もう一度試してください。'
          )}
        </p>
      )}
    </form>
  )
}
