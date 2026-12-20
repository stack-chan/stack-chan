import { Film, LocateFixed, Pencil, Plus } from 'lucide-react'

import { useI18n } from '@/app/i18n-provider'
import { Badge } from '@/components/ui/badge'
import { Button } from '@/components/ui/button'
import type { NamedScene } from './project-types'
import type { SceneUses } from './scene-usage'

export function SceneLibrary({
  scenes,
  sceneUses,
  received,
  onCreate,
  onEdit,
  onAddBlock,
  onFocusBlock,
}: {
  scenes: readonly NamedScene[]
  sceneUses?: SceneUses
  received: boolean
  onCreate: () => void
  onEdit: (sceneId: string) => void
  onAddBlock: (sceneId: string) => void
  onFocusBlock: (blockId: string) => void
}) {
  const { locale, t } = useI18n()
  const formatDuration = new Intl.NumberFormat(locale, { maximumFractionDigits: 3 })
  const needsEventConnection =
    sceneUses &&
    scenes.some(({ id }) => {
      const uses = sceneUses.get(id) ?? []
      return uses.length === 0 || uses.some(({ events }) => events.length === 0)
    })

  return (
    <section
      aria-labelledby="project-scenes-heading"
      className="grid min-w-0 gap-3 rounded-xl border bg-card p-3"
      data-testid="scene-library"
    >
      <div className="flex flex-wrap items-center justify-between gap-x-3 gap-y-2">
        <div className="flex min-w-0 flex-wrap items-center gap-x-2 gap-y-1">
          <Film className="size-4 shrink-0 text-muted-foreground" aria-hidden="true" />
          <h2 id="project-scenes-heading" className="text-sm font-semibold">
            {t('シーンライブラリ')}
          </h2>
          {received && (
            <span className="text-xs text-muted-foreground" role="status">
              {t('シーンを受け取りました')}
            </span>
          )}
        </div>
        <Button variant="outline" onClick={onCreate}>
          <Plus aria-hidden="true" />
          {t('新しいシーン')}
        </Button>
      </div>
      {scenes.length === 0 ? (
        <p className="text-sm text-muted-foreground">{t('このプロジェクトにはまだシーンがありません。')}</p>
      ) : (
        <ul className="divide-y rounded-lg border bg-background">
          {scenes.map((scene) => {
            const uses = sceneUses?.get(scene.id) ?? []
            const events = [...new Set(uses.flatMap((use) => use.events))]
            return (
              <li
                key={scene.id}
                data-scene-id={scene.id}
                className="flex min-w-0 flex-wrap items-center justify-between gap-x-5 gap-y-2 px-3 py-2"
              >
                <div className="grid min-w-0 flex-1 basis-48 gap-1">
                  <span className="text-sm font-medium [overflow-wrap:anywhere]">{scene.name}</span>
                  <div className="flex min-w-0 flex-wrap items-center gap-x-2 gap-y-1 text-xs text-muted-foreground">
                    <span className="tabular-nums">
                      {t('{duration} 秒', { duration: formatDuration.format(scene.draft.durationMs / 1000) })}
                    </span>
                    {sceneUses &&
                      (events.length ? (
                        events.map((event) => (
                          <Badge
                            variant="secondary"
                            key={event}
                            className="h-auto min-h-5 max-w-full whitespace-normal"
                          >
                            {t('イベントに接続: {event}', { event })}
                          </Badge>
                        ))
                      ) : (
                        <Badge variant="outline">{t('未接続')}</Badge>
                      ))}
                  </div>
                </div>
                <div className="flex min-w-0 flex-wrap items-center gap-1">
                  {uses.map(({ blockId, events }, index) => (
                    <Button
                      key={blockId}
                      variant="ghost"
                      aria-label={
                        uses.length === 1
                          ? t('{name}の再生ブロックを表示', { name: scene.name })
                          : t('{name}の再生ブロック {index} を表示', { name: scene.name, index: index + 1 })
                      }
                      title={events.join(' / ') || t('未接続')}
                      onClick={() => onFocusBlock(blockId)}
                    >
                      <LocateFixed aria-hidden="true" />
                      {t('再生ブロックを表示')}
                      {uses.length > 1 && <span className="tabular-nums">{index + 1}</span>}
                    </Button>
                  ))}
                  <Button
                    variant="outline"
                    disabled={!sceneUses}
                    aria-label={t('{name}の再生ブロックを追加', { name: scene.name })}
                    onClick={() => onAddBlock(scene.id)}
                  >
                    <Plus aria-hidden="true" />
                    {t('再生ブロックを追加')}
                  </Button>
                  <Button
                    variant="outline"
                    aria-label={t('{name}をシーンスタジオで編集', { name: scene.name })}
                    onClick={() => onEdit(scene.id)}
                  >
                    <Pencil aria-hidden="true" />
                    {t('シーンを編集')}
                  </Button>
                </div>
              </li>
            )
          })}
        </ul>
      )}
      {needsEventConnection && (
        <p className="text-xs text-muted-foreground">{t('再生ブロックをイベントにつなぐと、MODで再生できます。')}</p>
      )}
    </section>
  )
}
