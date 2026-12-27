import { copyFileSync, cpSync, mkdirSync, readdirSync } from 'node:fs'
import { dirname, join } from 'node:path'
import { fileURLToPath } from 'node:url'

const gallerySamples = fileURLToPath(new URL('../mod-gallery/samples/', import.meta.url))
const examples = fileURLToPath(new URL('../../firmware/ports/moddable/mods/examples/', import.meta.url))

function filesIn(directory, select = () => true) {
  return readdirSync(join(examples, directory), { withFileTypes: true })
    .filter((entry) => entry.isFile() && select(entry.name))
    .map((entry) => entry.name)
    .sort()
}

export function gallerySourceFiles() {
  const files = new Map()
  const add = (target, source, names) => {
    for (const name of names) files.set(`${target}/${name}`, join(examples, source, name))
  }
  const runtimeSource = (name) => /\.(?:js|ts|json)$/.test(name) && !/\.test\./.test(name)

  for (const [sample, example] of [
    ['codex-voice', 'dock_bridge'],
    ['mcp', 'mcp'],
    ['mediapipe-ble', 'mediapipe_ble'],
  ]) {
    add(`${sample}/mod`, example, filesIn(example, runtimeSource))
  }

  for (const [sample, example] of [
    ['ai-conversation', 'ai_conversation'],
    ['pose-sync', 'pose_sync'],
    ['image-avatar-lite', 'image_avatar_lite'],
  ]) {
    const names = filesIn(example, (name) => name === 'manifest.json' || (name.endsWith('.js') && runtimeSource(name)))
    add(`${sample}/mod`, example, names)
  }
  add('image-avatar-lite/mod/assets', 'image_avatar_lite/assets', filesIn('image_avatar_lite/assets'))
  add('image-avatar-lite', 'image_avatar_lite', ['LICENSE-M5Core2ImageAvatarLite_AI.txt'])

  for (const folder of ['media_player', 'media_player/podcast', 'media_player/podcast/strings']) {
    add(`media-player/mod/${folder}`, folder, filesIn(folder, runtimeSource))
  }
  add('media-player/mod/media_player', 'media_player', [
    'podcast/assets/PodcastCJK-chars.txt',
    'web_radio/config.ts',
  ])
  add('media-player', 'media_player', ['README.md'])
  files.set(
    'media-player/LICENSE.font.txt',
    fileURLToPath(new URL('../../firmware/ports/moddable/host/modules/ui/assets/fonts/StackchanCJK-Regular.LICENSE.txt', import.meta.url))
  )

  const minigames = 'stackchan_minigames'
  add('stackchan-minigames/miniapp', minigames, [
    'manifest.json',
    'miniapp.ts',
    'README.md',
    'README_ja.md',
    'LICENSE.mouse-follower',
    ...filesIn(`${minigames}/assets`).map((name) => `assets/${name}`),
  ])
  add('ui-playground/miniapp', `${minigames}/mini_app_ui_sample`, ['manifest.json', 'miniapp.ts'])

  return files
}

export function stageGallerySamples(destination) {
  cpSync(gallerySamples, destination, { recursive: true })
  for (const [path, source] of gallerySourceFiles()) {
    const target = join(destination, path)
    mkdirSync(dirname(target), { recursive: true })
    copyFileSync(source, target)
  }
}
