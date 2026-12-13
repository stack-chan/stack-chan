import type { GestureObject } from './hand-prop-sprites'
import type { Draft } from './model'
import { timelineFor, type CompiledTimeline } from './timeline'

function timelineSource(timeline: CompiledTimeline, sprites: Map<GestureObject, number>, spriteName: string): string {
  const cues = timeline.cues.map(({ atMs, frame }) => {
    const fields = Object.entries(frame).map(([key, value]) => {
      if (key === 'object' && frame.object && 'layers' in frame.object) {
        const index = sprites.get(frame.object) ?? sprites.size
        sprites.set(frame.object, index)
        return `object: ${spriteName}[${index}]`
      }
      return `${key}: ${JSON.stringify(value)}`
    })
    return `    { atMs: ${atMs}, frame: { ${fields.join(', ')} } }`
  })
  return `{
  durationMs: ${timeline.durationMs},
  cues: [
${cues.join(',\n')},
  ],
}`
}

function spriteSource(sprites: Map<GestureObject, number>, name: string, typed = false): string {
  if (!sprites.size) return ''
  return `// Prop animations require the five hand-props-*.png resources and a Host with Scene object layers.
const ${name}${typed ? ': readonly SceneObject[]' : ''} = ${JSON.stringify([...sprites.keys()], null, 2)}

`
}

export function emitNamedSceneTimelines(timelines: readonly CompiledTimeline[]): string {
  // Share each atlas frame across all referenced scenes in the generated MOD.
  const sprites = new Map<GestureObject, number>()
  const name = 'visualSceneSpriteFrames'
  const entries = timelines.map((timeline) =>
    timelineSource(timeline, sprites, name)
      .split('\n')
      .map((line) => `  ${line}`)
      .join('\n')
  )
  return `${spriteSource(sprites, name)}const visualSceneTimelines = [
${entries.join(',\n')},
]`
}

function modSource(draft: Draft, token?: string): string {
  const typed = token === undefined
  const sprites = new Map<GestureObject, number>()
  const source = timelineSource(timelineFor(draft), sprites, 'spriteFrames')
  const typeImport = typed
    ? `\nimport type { ${sprites.size ? 'SceneObject, ' : ''}Timeline } from 'stackchan/scene'`
    : ''
  const typeAnnotation = typed ? ': Timeline' : ''
  const reportError = typed
    ? `const reportError = (code: string) => {
      if (!context.lifecycle.closed) context.log.error('[scene-studio] ' + code)
    }`
    : `const prefix = ${JSON.stringify(`[scene-studio:${token}] `)}
    const reportError = (code) => trace(prefix + 'error ' + code + '\\n')`
  const start = typed ? '' : "\n      trace(prefix + 'started\\n')"
  const finish = typed ? '' : "\n      trace(prefix + 'finished\\n')"
  return `import { defineMod } from 'mod-kit'${typeImport}

${spriteSource(sprites, 'spriteFrames', typed)}const timeline${typeAnnotation} = ${source}

export default defineMod({
  setup(context) {
    ${reportError}
    const play = async () => {
      const created = context.scene.create(timeline)
      if (created.ok === false) return reportError(created.error.code)
      const scene = created.value
      const started = await scene.start()
      if (started.ok === false) return reportError(started.error.code)${start}
      const result = await scene.play()
      if (result.ok === false) return reportError(result.error.code)${finish}
    }
    void play().catch(() => reportError('output-failed'))
  },
})
`
}

export function exportMod(draft: Draft): string {
  return modSource(draft)
}

export function previewMod(draft: Draft, token: string): string {
  if (typeof token !== 'string' || token.length === 0 || /[^A-Za-z0-9-]/.test(token)) {
    throw new TypeError('A preview token must use ASCII letters, digits or hyphens.')
  }
  return modSource(draft, token)
}
