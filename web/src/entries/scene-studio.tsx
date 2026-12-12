import { AppShell } from '@/app/app-shell'
import { mountApp } from '@/app/mount'
import { SceneStudioPage } from '@/features/scene-studio/scene-studio-page'
import '@/styles/globals.css'
import '@/features/scene-studio/scene-studio.css'

mountApp(
  <AppShell current="scene-studio" surfaceName="Scene Studio" rootHref="../">
    <SceneStudioPage />
  </AppShell>
)
