import tailwindcss from '@tailwindcss/vite'
import react from '@vitejs/plugin-react'
import { createHash } from 'node:crypto'
import { cpSync, existsSync, mkdirSync, readFileSync, readdirSync } from 'node:fs'
import { dirname, join } from 'node:path'
import { fileURLToPath, URL } from 'node:url'
import { defineConfig, type Plugin } from 'vite'
import { gallerySourceFiles, stageGallerySamples } from './scripts/gallery-samples.mjs'

const page = (path: string) => fileURLToPath(new URL(path, import.meta.url))

const wasmBuildId = () => {
  const artifacts = [page('./simulator/mc.js'), page('./simulator/mc.wasm')]
  if (artifacts.some((artifact) => !existsSync(artifact))) return 'development'
  const hash = createHash('sha256')
  for (const artifact of artifacts) hash.update(readFileSync(artifact))
  return hash.digest('hex').slice(0, 16)
}

const serveGallerySources = (): Plugin => ({
  name: 'serve-stackchan-gallery-sources',
  configureServer(server) {
    server.middlewares.use('/mod-gallery/samples', (request, response, next) => {
      if (request.method !== 'GET' && request.method !== 'HEAD') return next()
      const source = gallerySourceFiles().get(new URL(request.url ?? '/', 'http://localhost').pathname.slice(1))
      if (!source) return next()
      let content: Buffer
      try {
        content = readFileSync(source)
      } catch {
        return next()
      }
      const contentType = source.endsWith('.json')
        ? 'application/json'
        : source.endsWith('.png')
          ? 'image/png'
          : 'text/plain; charset=utf-8'
      response.setHeader('Content-Type', contentType)
      response.setHeader('Content-Length', content.length)
      response.end(request.method === 'HEAD' ? undefined : content)
    })
  },
})

const copyRuntimeAssets = (): Plugin => ({
  name: 'copy-stackchan-runtime-assets',
  apply: 'build',
  closeBundle() {
    const copy = (source: string, target: string) => {
      if (!existsSync(source)) return
      mkdirSync(dirname(target), { recursive: true })
      cpSync(source, target, { recursive: true })
    }
    copy(page('./simulator/assets'), page('./dist/simulator/assets'))
    copy(page('./simulator/samples'), page('./dist/simulator/samples'))
    copy(page('./mod-gallery/catalog.json'), page('./dist/mod-gallery/catalog.json'))
    stageGallerySamples(page('./dist/mod-gallery/samples'))
    for (const name of readdirSync(page('./flash'))) {
      if (name.endsWith('.json')) copy(page(`./flash/${name}`), page(`./dist/flash/${name}`))
    }
    copy(page('./flash/tech.moddable.stackchan'), page('./dist/flash/tech.moddable.stackchan'))
    for (const name of ['mc.js', 'mc.wasm']) {
      copy(join(page('./simulator'), name), join(page('./dist/simulator'), name))
    }
  },
})

export default defineConfig({
  base: './',
  define: {
    'import.meta.env.VITE_WASM_BUILD_ID': JSON.stringify(wasmBuildId()),
  },
  plugins: [react(), tailwindcss(), serveGallerySources(), copyRuntimeAssets()],
  server: {
    fs: {
      allow: [
        page('.'),
        page('../firmware/host/app/mod-host-api.js'),
        page('../firmware/host/modules/ui/state/face-state.ts'),
        page('../firmware/host/modules/ui/components/hands/hand-sprites.ts'),
        page('../firmware/host/modules/ui/components/hands/assets/hands-outer-mask.png'),
        page('../firmware/host/modules/ui/components/hands/assets/hands-inner-mask.png'),
        page('../firmware/host/modules/ui/assets/images/emoticon.png'),
      ],
    },
  },
  resolve: {
    alias: {
      '@/editor': fileURLToPath(new URL('./editor', import.meta.url)),
      '@': fileURLToPath(new URL('./src', import.meta.url)),
    },
  },
  build: {
    outDir: 'dist',
    rollupOptions: {
      input: {
        home: page('./index.html'),
        flash: page('./flash/index.html'),
        preference: page('./preference/index.html'),
        gallery: page('./mod-gallery/index.html'),
        mediapipe: page('./mediapipe/index.html'),
        simulator: page('./simulator/index.html'),
        editor: page('./editor/index.html'),
        tutorial: page('./editor/tutorial.html'),
        faceEditor: page('./face-editor/index.html'),
        sceneStudio: page('./scene-studio/index.html'),
        avatarDsl: page('./avatar-dsl/index.html'),
      },
    },
  },
})
