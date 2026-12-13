import { CodeXml, Copy, Download } from 'lucide-react'
import { useMemo, useRef, useState } from 'react'

import { useI18n } from '@/app/i18n-provider'
import { Button, buttonVariants } from '@/components/ui/button'
import { Dialog, DialogContent, DialogDescription, DialogTitle, DialogTrigger } from '@/components/ui/dialog'

import { exportMod, isGesture, type Draft } from './model'

export function SceneExportDialog({
  draft,
  disabled,
  onPrepare,
}: {
  draft: Draft
  disabled: boolean
  onPrepare: () => boolean
}) {
  const { t } = useI18n()
  const code = useMemo(() => exportMod(draft), [draft])
  const source = useRef<HTMLTextAreaElement>(null)
  const [open, setOpen] = useState(false)
  const [copyResult, setCopyResult] = useState<{ code: string; success: boolean } | null>(null)
  const hasGestures = draft.cues.some((cue) => isGesture(cue.hands))
  const hasNeck = draft.cues.some((cue) => cue.neck !== undefined)

  async function copyCode() {
    try {
      await navigator.clipboard.writeText(code)
      setCopyResult({ code, success: true })
    } catch {
      if (source.current?.value === code) {
        source.current.focus()
        source.current.select()
      }
      setCopyResult({ code, success: false })
    }
  }

  return (
    <Dialog
      open={open}
      onOpenChange={(nextOpen) => {
        if (nextOpen && !onPrepare()) return
        if (!nextOpen) setCopyResult(null)
        setOpen(nextOpen)
      }}
    >
      <DialogTrigger render={<Button type="button" variant="outline" disabled={disabled} />}>
        <CodeXml aria-hidden="true" />
        {t('MOD 出力')}
      </DialogTrigger>
      <DialogContent className="scene-studio-dialog sm:max-w-xl" closeLabel={t('閉じる')}>
        <DialogTitle id="scene-export-heading">{t('MOD コード')}</DialogTitle>
        <DialogDescription>{t('コピーしたコードを Host API 9 の MOD の mod.ts に貼り付けます。')}</DialogDescription>
        {hasGestures && (
          <p className="scene-studio-help">
            {t('小道具アニメーションにはレイヤー描画に対応した Host と、MOD に同梱するマスク素材が必要です。')}{' '}
            {t(
              'ZIP を firmware/mods/examples/my-scene/ に展開し、manifest.json と同じ場所にコードを mod.ts として保存します。'
            )}
          </p>
        )}
        {hasNeck && (
          <p className="scene-studio-help">
            {t(
              '首のキーを含む MOD を実機で実行すると、機種の可動範囲内で首が動きます。Scene Studio はシミュレーター上で動作します。'
            )}
          </p>
        )}
        <textarea
          ref={source}
          className="scene-studio-code"
          aria-labelledby="scene-export-heading"
          value={code}
          readOnly
          spellCheck={false}
          wrap="off"
          rows={9}
        />
        <div className="scene-studio-export-actions">
          {hasGestures && (
            <a className={buttonVariants({ variant: 'outline' })} href="./hand-props.zip" download>
              <Download aria-hidden="true" />
              {t('小道具のマスク素材をダウンロード')}
            </a>
          )}
          <Button type="button" onClick={() => void copyCode()}>
            <Copy aria-hidden="true" />
            {t('コードをコピー')}
          </Button>
        </div>
        {copyResult?.code === code && (
          <p role="status" className="scene-studio-help">
            {copyResult.success ? t('コードをコピーしました。') : t('選択したコードを手動でコピーしてください。')}
          </p>
        )}
      </DialogContent>
    </Dialog>
  )
}
