import type { FaceSkinPalette } from 'face-skin'
import { DEFAULT_FACE_PRIMARY_COLOR, DEFAULT_FACE_SECONDARY_COLOR, toPiuColorString } from 'face-state'
import { type Content as PiuContent, type Port as PiuPort, type Texture as PiuTexture, Port } from 'piu/MC'

const MAX_FRAME_HOLD_MS = 0x7fffffff

export type HandPropPosition = Readonly<{ x: number; y: number }>

export type HandPropFrame = Readonly<{
  sourceX: number
  sourceY: number
  holdMs: number
  damage?: readonly [x: number, y: number, width: number, height: number]
}>

export type HandPropAnimationSpec = HandPropPosition &
  Readonly<{
    width: number
    height: number
    steps: readonly HandPropFrame[]
    propColors?: readonly string[]
  }>

type HandPropTextures = Readonly<{
  primary: PiuTexture
  secondary: PiuTexture
  colorLayers?: readonly PiuTexture[]
}>

type HandPropUI = {
  addEffect(effect: PiuContent): void
  removeEffect(effect: PiuContent): void
}

export type HandPropAnimationOptions<Name extends string> = HandPropTextures &
  Readonly<{
    ui: HandPropUI
    animations: Readonly<Record<Name, HandPropAnimationSpec>>
  }>

export interface HandPropPlayer<Name extends string> {
  play(name: Name, position?: HandPropPosition): void
  close(): void
}

function isPositiveInteger(value: number): boolean {
  return Number.isSafeInteger(value) && value > 0
}

function fits(x: number, y: number, width: number, height: number, maxWidth: number, maxHeight: number): boolean {
  return (
    Number.isSafeInteger(x) &&
    Number.isSafeInteger(y) &&
    x >= 0 &&
    y >= 0 &&
    isPositiveInteger(width) &&
    isPositiveInteger(height) &&
    x + width <= maxWidth &&
    y + height <= maxHeight
  )
}

function copyAnimation(
  name: string,
  animation: HandPropAnimationSpec,
  atlasWidth: number,
  atlasHeight: number,
  colorLayers: readonly PiuTexture[],
): HandPropAnimationSpec {
  if (!animation) throw new RangeError(`Missing hand prop animation: ${name}`)
  const { x, y, width, height, steps, propColors } = animation
  if (
    !Number.isSafeInteger(x) ||
    !Number.isSafeInteger(y) ||
    !isPositiveInteger(width) ||
    !isPositiveInteger(height) ||
    !Array.isArray(steps) ||
    steps.length === 0
  ) {
    throw new RangeError(`Invalid hand prop animation: ${name}`)
  }

  let colors: string[] | undefined
  if (propColors !== undefined) {
    if (!Array.isArray(propColors) || !propColors.length || propColors.length !== colorLayers.length) {
      throw new RangeError(`Hand prop colors must match the color layers: ${name}`)
    }
    colors = Array.from(propColors, (color) => {
      if (typeof color !== 'string' || !/^#[\da-f]{6}$/i.test(color)) {
        throw new RangeError(`Expected a hex RGB hand prop color: ${name}`)
      }
      return color
    })
    for (const layer of colorLayers) {
      atlasWidth = Math.min(atlasWidth, layer.width)
      atlasHeight = Math.min(atlasHeight, layer.height)
    }
  }

  const frames = Array.from(steps, (step: HandPropFrame, index) => {
    if (
      !step ||
      !isPositiveInteger(step.holdMs) ||
      step.holdMs > MAX_FRAME_HOLD_MS ||
      !fits(step.sourceX, step.sourceY, width, height, atlasWidth, atlasHeight)
    ) {
      throw new RangeError(`Invalid hand prop frame: ${name}[${index}]`)
    }
    const { sourceX, sourceY, holdMs, damage } = step
    if (damage === undefined) return { sourceX, sourceY, holdMs }
    if (
      !Array.isArray(damage) ||
      damage.length !== 4 ||
      !fits(damage[0], damage[1], damage[2], damage[3], width, height)
    ) {
      throw new RangeError(`Invalid hand prop damage: ${name}[${index}]`)
    }
    return { sourceX, sourceY, holdMs, damage: [damage[0], damage[1], damage[2], damage[3]] as const }
  })
  return { x, y, width, height, steps: frames, propColors: colors }
}

class HandPropBehavior extends Behavior {
  #primary!: PiuTexture
  #secondary!: PiuTexture
  #colorLayers!: readonly PiuTexture[]
  #primaryColor = DEFAULT_FACE_PRIMARY_COLOR
  #secondaryColor = DEFAULT_FACE_SECONDARY_COLOR
  #primaryTint = toPiuColorString(DEFAULT_FACE_PRIMARY_COLOR)
  #secondaryTint = toPiuColorString(DEFAULT_FACE_SECONDARY_COLOR)
  #displaying = false
  #enabled = true
  #animation: HandPropAnimationSpec | undefined
  #step = 0
  #x = 0
  #y = 0

  onCreate(_port: PiuPort, { primary, secondary, colorLayers = [] }: HandPropTextures): void {
    this.#primary = primary
    this.#secondary = secondary
    this.#colorLayers = colorLayers
  }

  onDisplaying(port: PiuPort): void {
    this.#displaying = true
    this.#start(port)
  }

  onUndisplaying(port: PiuPort): void {
    this.#displaying = false
    port.stop()
  }

  setMotionsEnabled(port: PiuPort, enabled: boolean): void {
    if (enabled === this.#enabled) return
    this.#enabled = enabled
    if (enabled) this.#start(port)
    else port.stop()
  }

  onFaceSkin(port: PiuPort, { primaryColor, secondaryColor }: FaceSkinPalette): void {
    if (primaryColor === this.#primaryColor && secondaryColor === this.#secondaryColor) return
    this.#primaryColor = primaryColor
    this.#secondaryColor = secondaryColor
    this.#primaryTint = toPiuColorString(primaryColor)
    this.#secondaryTint = toPiuColorString(secondaryColor)
    this.#invalidateBounds(port)
  }

  play(port: PiuPort, animation: HandPropAnimationSpec, x: number, y: number): void {
    port.stop()
    this.#invalidateBounds(port)
    this.#animation = animation
    this.#step = 0
    this.#x = x
    this.#y = y
    this.#invalidateBounds(port)
    this.#start(port)
  }

  clear(port: PiuPort): void {
    port.stop()
    this.#invalidateBounds(port)
    this.#animation = undefined
  }

  onTimeChanged(port: PiuPort): void {
    const animation = this.#animation
    if (!this.#enabled || !this.#displaying || !animation || animation.steps.length < 2) return
    this.#step = (this.#step + 1) % animation.steps.length
    const step = animation.steps[this.#step]
    port.interval = step.holdMs
    if (step.damage) {
      const [x, y, width, height] = step.damage
      this.#invalidate(port, this.#x + x, this.#y + y, width, height)
    } else {
      this.#invalidateBounds(port)
    }
  }

  onDraw(port: PiuPort, x: number, y: number, width: number, height: number): void {
    const animation = this.#animation
    if (!animation) return
    const { width: frameWidth, height: frameHeight, propColors } = animation
    const left = this.#x
    const top = this.#y
    if (x >= left + frameWidth || x + width <= left || y >= top + frameHeight || y + height <= top) return
    const { sourceX, sourceY } = animation.steps[this.#step]
    if (propColors) {
      for (let index = 0; index < propColors.length; index++) {
        port.drawTexture(
          this.#colorLayers[index],
          propColors[index],
          left,
          top,
          sourceX,
          sourceY,
          frameWidth,
          frameHeight,
        )
      }
    }
    port.drawTexture(this.#primary, this.#primaryTint, left, top, sourceX, sourceY, frameWidth, frameHeight)
    port.drawTexture(this.#secondary, this.#secondaryTint, left, top, sourceX, sourceY, frameWidth, frameHeight)
  }

  #invalidateBounds(port: PiuPort): void {
    const animation = this.#animation
    if (!animation) return
    this.#invalidate(port, this.#x, this.#y, animation.width, animation.height)
  }

  #invalidate(port: PiuPort, x: number, y: number, width: number, height: number): void {
    const left = Math.max(0, x)
    const top = Math.max(0, y)
    const right = Math.min(port.width, x + width)
    const bottom = Math.min(port.height, y + height)
    if (left < right && top < bottom) port.invalidate(left, top, right - left, bottom - top)
  }

  #start(port: PiuPort): void {
    const animation = this.#animation
    if (!this.#displaying || !this.#enabled || !animation || animation.steps.length < 2) return
    port.interval = animation.steps[this.#step].holdMs
    port.start()
  }
}

function createHandPropPlayer<Name extends string>({
  ui,
  primary,
  secondary,
  colorLayers = [],
  animations,
}: HandPropAnimationOptions<Name>): HandPropPlayer<Name> {
  const atlasWidth = Math.min(primary.width, secondary.width)
  const atlasHeight = Math.min(primary.height, secondary.height)
  const layers = Array.from(colorLayers)
  const definitions = new Map<Name, HandPropAnimationSpec>()
  for (const name of Object.keys(animations) as Name[]) {
    definitions.set(name, copyAnimation(name, animations[name], atlasWidth, atlasHeight, layers))
  }
  if (definitions.size === 0) throw new RangeError('Expected at least one hand prop animation')

  let port: PiuPort | undefined = new Port(
    { primary, secondary, colorLayers: layers },
    { left: 0, right: 0, top: 0, bottom: 0, active: false, Behavior: HandPropBehavior },
  )
  ui.addEffect(port)

  return {
    play(name, position) {
      if (!port) throw new Error('Hand prop player is closed')
      const animation = definitions.get(name)
      if (!animation) throw new RangeError(`Unknown hand prop animation: ${name}`)
      const { x, y } = position ?? animation
      if (!Number.isSafeInteger(x) || !Number.isSafeInteger(y)) {
        throw new RangeError('Expected integer hand prop coordinates')
      }
      const behavior = port.behavior as HandPropBehavior
      behavior.play(port, animation, x, y)
    },
    close() {
      const current = port
      if (!current) return
      port = undefined
      definitions.clear()
      const behavior = current.behavior as HandPropBehavior
      behavior.clear(current)
      ui.removeEffect(current)
    },
  }
}

export const HandPropAnimation = { create: createHandPropPlayer }
