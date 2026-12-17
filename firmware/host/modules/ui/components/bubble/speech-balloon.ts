import { createFaceState, type FaceState, toPiuColorNumber, toPiuColorString } from 'face-state'
import {
  type BehaviorConstructor,
  Container,
  Content,
  Label,
  type Container as PiuContainer,
  type Content as PiuContent,
  type Label as PiuLabel,
  type Skin as PiuSkin,
  type Style as PiuStyle,
  type Text as PiuText,
  type Texture as PiuTexture,
  Skin,
  Style,
  Text,
  Texture,
} from 'piu/MC'
import { uiFont } from 'ui-theme'

// The pt-BR Latin font has no CJK/kana glyphs; MOD text in those scripts
// (for example a Japanese warning balloon) falls back to the k8x12 font.
function balloonFont(text: string | undefined): string {
  if (text && /[\u3040-\u30ff\u3400-\u9fff\uf900-\ufaff]/.test(text)) return 'k8x12-12'
  return uiFont()
}

let bubbleTexture: PiuTexture | null = null
let bubbleSkinCache: Map<string, PiuSkin> | null = null
let textStyleCache: Map<string, PiuStyle> | null = null

const defaultOptions = {
  left: 16,
  right: 16,
  bottom: 12,
  minHeight: 44,
  paddingX: 18,
  paddingY: 10,
  text: 'Hello from Stack-chan',
}

type SpeechBalloonTail = 'top-left' | 'top-right' | 'bottom-left' | 'bottom-right'

type BalloonOptions = {
  name?: string
  left?: number
  right?: number
  top?: number
  bottom?: number
  width?: number
  height?: number
  rows?: number
  minHeight?: number
  padding?: number
  paddingX?: number
  paddingY?: number
  text?: string
  font?: string
  tail?: SpeechBalloonTail
  // Legacy options kept for compatibility.
  space?: number
  radius?: number
  speed?: number
}

type WithSkin = PiuContent & { skin?: unknown }
type ResizableContainer = PiuContainer & {
  coordinates?: {
    left?: number
    right?: number
    top?: number
    bottom?: number
    width?: number
    height?: number
  }
}

type BalloonContainerOptions = {
  name?: string
  left?: number
  right?: number
  top?: number
  bottom?: number
  width?: number
  height?: number
  clip: boolean
  Behavior: BehaviorConstructor<PiuContainer>
}

function resolveDimension(value: number | undefined, fallback: number): number {
  if (value === undefined) return fallback
  return value
}

function getTextStyle(font: string, color: number | string): PiuStyle {
  if (!textStyleCache) textStyleCache = new Map()
  const styleColor = typeof color === 'number' ? toPiuColorString(color) : color
  const key = `${font}:${styleColor}`
  const cached = textStyleCache.get(key)
  if (cached) return cached
  const style = new Style({ font, color: styleColor, horizontal: 'left' })
  textStyleCache.set(key, style)
  return style
}

type BubbleTextureRegion = {
  x: number
  y: number
  height: number
  top: number
}

const tailTextureRegions: Record<SpeechBalloonTail, BubbleTextureRegion> = {
  'bottom-left': { x: 0, y: 0, height: 25, top: 12 },
  'bottom-right': { x: 204, y: 0, height: 25, top: 12 },
  'top-left': { x: 0, y: 25, height: 28, top: 15 },
  'top-right': { x: 204, y: 25, height: 28, top: 15 },
}

function resolveTail(options: BalloonOptions): SpeechBalloonTail {
  if (options.tail !== undefined) return options.tail
  return options.top !== undefined ? 'bottom-left' : 'top-left'
}

function getBubbleSkin(color: number, tail: SpeechBalloonTail): PiuSkin {
  if (!bubbleSkinCache) bubbleSkinCache = new Map()
  const key = `${color}:${tail}`
  const cached = bubbleSkinCache.get(key)
  if (cached) return cached
  if (!bubbleTexture) bubbleTexture = new Texture('bubble.png')
  const skinColor = toPiuColorString(color)
  const textureRegion = tailTextureRegions[tail]
  const skin = new Skin({
    texture: bubbleTexture,
    color: [skinColor],
    x: textureRegion.x,
    y: textureRegion.y,
    width: 204,
    height: textureRegion.height,
    left: 24,
    right: 24,
    top: textureRegion.top,
    bottom: 12,
  })
  bubbleSkinCache.set(key, skin)
  return skin
}

export const SpeechBalloon = Container.template((opts: BalloonOptions = {}) => {
  const o = { ...defaultOptions, ...opts }
  const font = opts.font ?? balloonFont(opts.text ?? o.text)
  const paddingX = resolveDimension(opts.paddingX ?? opts.padding, defaultOptions.paddingX)
  const paddingY = resolveDimension(opts.paddingY ?? opts.padding, defaultOptions.paddingY)
  const minHeight = resolveDimension(opts.minHeight, defaultOptions.minHeight)
  const rowCount = opts.rows === undefined ? 0 : Math.max(1, Math.min(8, Math.floor(opts.rows)))
  const tail = resolveTail(opts)

  const style = getTextStyle(font, '#000')
  const lineHeight = Math.max(1, style.measure('Mg').height ?? 0)
  const fixedHeight = opts.height ?? (rowCount ? Math.max(minHeight, paddingY * 2 + lineHeight * rowCount) : undefined)
  let background: WithSkin | null = null
  let bodyText: PiuText | null = null
  let rowLabels: PiuLabel[] = []
  let currentLines: readonly string[] = []
  let currentText = o.text ?? ''
  let currentPrimary: number | null = null
  let currentSecondary: number | null = null
  let currentFace: FaceState = createFaceState()
  let layoutWidth = 0
  let textInitialized = false

  const left = opts.left ?? defaultOptions.left
  const right = opts.right ?? defaultOptions.right
  const top = opts.top
  const bottom = opts.bottom ?? defaultOptions.bottom
  const width = opts.width

  const resolveWidth = (self: PiuContainer) => {
    const w = self.width
    if (w > 0) return w
    if (opts.width !== undefined) return opts.width
    return 240
  }

  const countWrappedLines = (text: string, maxWidth: number) => {
    if (!text || text.length === 0) return 1
    const widthLimit = Math.max(1, maxWidth)
    let lines = 1
    let line = ''
    for (const ch of text) {
      if (ch === '\n') {
        lines += 1
        line = ''
        continue
      }
      const candidate = line + ch
      if ((style.measure(candidate).width ?? 0) <= widthLimit) {
        line = candidate
        continue
      }
      lines += 1
      line = ch
    }
    return lines
  }

  const resolveHeight = (self: PiuContainer, text: string) => {
    if (fixedHeight !== undefined) return fixedHeight
    const availableWidth = resolveWidth(self) - paddingX * 2
    const lines = countWrappedLines(text ?? '', availableWidth)
    return Math.max(minHeight, paddingY * 2 + lineHeight * lines)
  }

  const applyHeight = (self: ResizableContainer, height: number) => {
    const currentHeight = self.coordinates?.height ?? self.height
    if (currentHeight === height) return
    self.coordinates = { ...(self.coordinates ?? {}), height }
  }

  const containerOptions: BalloonContainerOptions = {
    name: opts.name ?? 'SpeechBalloon',
    clip: true,
    Behavior: class extends Behavior<PiuContainer> {
      ensureParts(self: PiuContainer) {
        // Fixed-height text and background already stretch with their parent.
        // Reading self.width here forces Piu to finish pending layout on every
        // streamed text/mouth update, even though no parts need rebuilding.
        if (fixedHeight !== undefined && background && (bodyText || rowLabels.length)) return
        const w = resolveWidth(self)
        if (background && (bodyText || rowLabels.length) && layoutWidth === w) return
        if (background || bodyText || rowLabels.length) {
          self.empty()
          background = null
          bodyText = null
          rowLabels = []
        }
        currentPrimary = null
        currentSecondary = null
        layoutWidth = w
        background = new Content(null, {
          left: 0,
          right: 0,
          top: 0,
          bottom: 0,
        }) as WithSkin
        textInitialized = false
        self.add(background)
        if (rowCount) {
          rowLabels = Array.from(
            { length: rowCount },
            (_, row) =>
              new Label(null, {
                left: paddingX,
                right: paddingX,
                top: paddingY + row * lineHeight,
                height: lineHeight,
                string: '',
                style,
              }),
          )
          for (const label of rowLabels) self.add(label)
          this.setLines(self, currentLines)
        } else {
          bodyText = new Text(null, {
            left: paddingX,
            right: paddingX,
            top: paddingY,
            ...(fixedHeight === undefined ? {} : { height: Math.max(0, fixedHeight - paddingY * 2) }),
            string: '',
            style,
          })
          self.add(bodyText)
        }
        this.updatePalette(currentFace)
        this.updateText(self, currentText)
      }

      updatePalette(face: FaceState) {
        currentFace = face
        if (!background || (!bodyText && !rowLabels.length)) return
        const primary = toPiuColorNumber(face.theme.primary)
        const secondary = toPiuColorNumber(face.theme.secondary)
        if (primary === currentPrimary && secondary === currentSecondary) return
        currentPrimary = primary
        currentSecondary = secondary
        const bubbleColor = primary
        const textColor = secondary === bubbleColor ? 0x000000 : secondary
        background.skin = getBubbleSkin(bubbleColor, tail)
        const nextStyle = getTextStyle(font, textColor)
        if (bodyText) bodyText.style = nextStyle
        for (const label of rowLabels) label.style = nextStyle
      }

      updateText(self: PiuContainer, text: string) {
        if (!bodyText) return
        const nextText = text ?? ''
        if (textInitialized && bodyText.string === nextText) return
        textInitialized = true
        bodyText.string = nextText
        if (fixedHeight === undefined) {
          const nextHeight = resolveHeight(self, text ?? '')
          applyHeight(self as ResizableContainer, nextHeight)
        }
      }

      setText(self: PiuContainer, text: string) {
        currentText = text ?? ''
        this.ensureParts(self)
        this.updateText(self, currentText)
      }

      setLines(self: PiuContainer, lines: readonly string[]) {
        currentLines = lines.slice(-rowCount)
        this.ensureParts(self)
        for (let row = 0; row < rowLabels.length; row++) {
          const next = currentLines[row] ?? ''
          if (rowLabels[row].string !== next) rowLabels[row].string = next
        }
      }

      clear(self: PiuContainer) {
        if (rowCount) this.setLines(self, [])
        else this.setText(self, '')
      }

      onDisplaying(content: PiuContainer) {
        this.ensureParts(content)
        this.updatePalette(currentFace)
      }

      onFaceState(content: PiuContainer, face: FaceState) {
        this.ensureParts(content)
        this.updatePalette(face)
      }
    },
  }

  if (width !== undefined) {
    containerOptions.width = width
    if (opts.left !== undefined) {
      containerOptions.left = left
    } else if (opts.right !== undefined) {
      containerOptions.right = right
    } else {
      containerOptions.left = left
    }
  } else {
    containerOptions.left = left
    containerOptions.right = right
  }
  if (fixedHeight !== undefined) {
    containerOptions.height = fixedHeight
  }
  if (top !== undefined) {
    containerOptions.top = top
  } else {
    containerOptions.bottom = bottom
  }

  return containerOptions
})

export type { BalloonOptions as SpeechBalloonOptions, SpeechBalloonTail }
