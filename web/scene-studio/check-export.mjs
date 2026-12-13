import assert from 'node:assert/strict'
import { mkdirSync, mkdtempSync, readFileSync, rmdirSync, rmSync, writeFileSync } from 'node:fs'
import { registerHooks, stripTypeScriptTypes } from 'node:module'
import { join, relative, sep } from 'node:path'
import { setImmediate } from 'node:timers/promises'
import { fileURLToPath } from 'node:url'
import { API } from 'typescript/unstable/sync'

const firmware = new URL('../../firmware/', import.meta.url)
const { source, preview, positions } = JSON.parse(readFileSync(0, 'utf8'))

function checkTypes() {
  // Keep the temporary compiler project outside Vite's file watcher.
  const cache = fileURLToPath(new URL('../node_modules/.cache/', import.meta.url))
  mkdirSync(cache, { recursive: true })
  const directory = mkdtempSync(join(cache, 'scene-studio-export-'))
  const sdk = relative(directory, fileURLToPath(firmware)).split(sep).join('/')
  const config = join(directory, 'tsconfig.json')
  const entry = join(directory, 'mod.ts')
  const api = new API()
  try {
    writeFileSync(
      config,
      JSON.stringify({
        extends: `${sdk}/tsconfig.json`,
        compilerOptions: { moduleResolution: 'bundler', types: [], strict: true, noImplicitAny: true },
        include: [],
        files: ['mod.ts'],
      })
    )
    writeFileSync(
      entry,
      source +
        `
import type { Timeline as PublicTimeline } from '${sdk}/typings/scene'
const publicTimeline: PublicTimeline = timeline
type PublicFrame = PublicTimeline['cues'][number]['frame']
// @ts-expect-error The public timeline requires the host's numeric expression.
const badExpression: PublicFrame = { expression: 'NEUTRAL' }
// @ts-expect-error Only public effect names are allowed.
const badEffect: PublicFrame = { effect: 'guess' }
// @ts-expect-error Hand shapes must exist in the host sprites.
const badHands: PublicFrame = { hands: { right: { shape: 'wave', pose: { position: { x: 0, y: 0 }, rotation: { r: 0 } } } } }
// @ts-expect-error A layered sprite cannot also specify a solid color.
const mixedAppearance: PublicFrame = { object: { x: 0, y: 0, width: 1, height: 1, color: 0, layers: [] } }
// @ts-expect-error A sprite layer needs a numeric color or one of the two face palette keys.
const badLayer: PublicFrame = { object: { x: 0, y: 0, width: 1, height: 1, layers: [{ texture: 'atlas.png', sourceX: 0, sourceY: 0, color: 'outline' }] } }
// @ts-expect-error A neck pose needs both numeric components.
const badNeck: PublicFrame = { neck: { yaw: 0.15 } }
declare const context: Parameters<Parameters<typeof defineMod>[0]['setup']>[0]
// @ts-expect-error The MOD context must use the same checked Scene API.
context.scene.create({ expression: 'NEUTRAL' })
`
    )
    const snapshot = api.updateSnapshot({ openProjects: [config] })
    const project = snapshot.getProject(config)
    assert.ok(project?.program.getSourceFile(entry), 'TypeScript did not load the generated MOD')
    // Scope diagnostics to the consumer because the firmware project also needs the Moddable SDK.
    assert.deepEqual(
      [
        ...project.program.getConfigFileParsingDiagnostics(),
        ...project.program.getProgramDiagnostics(),
        ...project.program.getSyntacticDiagnostics(entry),
        ...project.program.getSemanticDiagnostics(entry),
      ],
      []
    )
  } finally {
    api.close()
    rmSync(entry, { force: true })
    rmSync(config, { force: true })
    rmdirSync(directory)
  }
}

async function playMod(code, failAt) {
  const aliases = new Map([
    ['mod-kit', 'host/app/mod-kit.ts'],
    ['context-scope', 'host/app/context-scope.ts'],
    ['stackchan/voice/scope', 'host/modules/voice/scope.ts'],
    ['stackchan-result', 'host/modules/util/result.ts'],
    ['effects/emoticon-keys', 'host/modules/ui/components/effects/emoticon-keys.ts'],
  ])
  const hooks = registerHooks({
    resolve(specifier, context, next) {
      const path = aliases.get(specifier)
      return path ? { url: new URL(path, firmware).href, shortCircuit: true } : next(specifier, context)
    },
  })
  try {
    const { createSceneRuntime } = await import(new URL('host/modules/scene/scene.ts', firmware).href)
    const { default: mod } = await import(`data:text/javascript,${encodeURIComponent(code)}`)
    const frames = []
    const closes = []
    const errors = []
    const markers = []
    globalThis.trace = (message) => markers.push({ message, presentations: frames.length, closes: closes.length })
    let now = 0
    let nextTick
    let timeline
    const runtime = createSceneRuntime(
      {
        acquire() {
          return {
            present(frame, atMs) {
              if (atMs === failAt) throw new Error('Scene output failed')
              frames.push({ atMs, frame })
            },
            close(reason) {
              closes.push(reason)
            },
          }
        },
      },
      {
        now: () => now,
        schedule(delay, run) {
          nextTick = { atMs: now + delay, run }
          return () => {
            nextTick = undefined
          }
        },
      }
    )
    await mod.onContextCreated(
      {
        scene: {
          create(scene) {
            timeline = scene
            return runtime.create(scene)
          },
        },
        log: {
          error(message) {
            errors.push(message)
          },
        },
      },
      {}
    )
    await setImmediate()
    for (const position of positions) {
      now = position
      if (nextTick && nextTick.atMs <= now) nextTick.run()
      await setImmediate()
    }
    await mod.onClose()
    return { timeline, frames, closes, errors, markers }
  } finally {
    delete globalThis.trace
    hooks.deregister()
  }
}

checkTypes()
process.stdout.write(
  JSON.stringify({
    exported: await playMod(stripTypeScriptTypes(source)),
    preview: await playMod(preview),
    startFailure: await playMod(preview, 0),
    playFailure: await playMod(preview, positions[0]),
  })
)
