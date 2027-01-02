import { AvatarExpression, ExpressionDirty } from 'avatar-expression'
import type {
  DrawerButtonSpec,
  DrawerButtonViewSpec,
  DrawerCapability,
  RobotUI,
  ShowBalloonOptions,
  UIEffect,
} from 'capabilities'
import { isMouthOpenRatio, isNormalizedGain } from 'domain-values'
import { SpeechBalloon } from 'effects/speech-balloon'
import {
  copyFaceState,
  createFaceState,
  type Emotion,
  type FaceEyeKey,
  type FaceState,
  type FaceThemeKey,
} from 'face-state'
import type { Pose, Vector3 } from 'stackchan-util'

type RuntimeUIPose = {
  body: Pose
  eyes: {
    left: Pose
    right: Pose
  }
}

type RuntimeUIOptions = {
  getPose: () => RuntimeUIPose
  getGazePoint: () => Vector3 | null | undefined
  isPaused: () => boolean
  onFaceMotionChanged?: () => void
}

type BalloonLayout = ShowBalloonOptions & { rows?: number }

const BALLOON_OPTION_KEYS = ['left', 'right', 'top', 'bottom', 'width', 'height', 'tail', 'rows'] as const

type SpeechBalloonBehavior = {
  setText?: (content: UIEffect, text: string) => void
  setLines?: (content: UIEffect, lines: readonly string[]) => void
}

function sameBalloonOptions(current: BalloonLayout | null, next: BalloonLayout): boolean {
  if (!current) return false
  return BALLOON_OPTION_KEYS.every((key) => current[key] === next[key])
}

export class StackchanRuntimeUI {
  #balloon: UIEffect | null = null
  #balloonOptions: BalloonLayout | null = null
  #drawerButtonSpecs = new Map<string, DrawerButtonSpec>()
  #drawerButtonStates = new Map<string, boolean>()
  #drawerRegistry: DrawerCapability
  #expression = new AvatarExpression()
  #sceneExpression?: { emotion?: Emotion }
  #sceneFaceState?: FaceState
  #faceMotionEnabled = true
  #faceMotionPauses = 0
  #options: RuntimeUIOptions
  #ui: RobotUI

  constructor(ui: RobotUI, options: RuntimeUIOptions) {
    this.#ui = ui
    this.#options = options
    this.#drawerRegistry = {
      addDrawerButton: (button) => this.addDrawerButton(button),
      removeDrawerButton: (key) => this.removeDrawerButton(key),
      clearDrawerButtons: () => this.clearDrawerButtons(),
      setDrawerButtonState: (key, active) => this.setDrawerButtonState(key, active),
    }
  }

  get drawer(): DrawerCapability {
    return this.#drawerRegistry
  }

  get ui(): RobotUI {
    return this.#ui
  }

  get faceMotionEnabled(): boolean {
    return this.#faceMotionEnabled
  }

  get faceMotionAllowed(): boolean {
    return this.#faceMotionEnabled && this.#faceMotionPauses === 0
  }

  setFaceMotionEnabled(enabled: boolean): void {
    const previouslyAllowed = this.faceMotionAllowed
    this.#faceMotionEnabled = enabled
    this.#syncFaceMotion(previouslyAllowed)
  }

  pauseFaceMotion(): () => void {
    const previouslyAllowed = this.faceMotionAllowed
    this.#faceMotionPauses += 1
    this.#syncFaceMotion(previouslyAllowed)
    let released = false
    return () => {
      if (released) return
      released = true
      const previouslyAllowed = this.faceMotionAllowed
      this.#faceMotionPauses -= 1
      this.#syncFaceMotion(previouslyAllowed)
    }
  }

  #syncFaceMotion(previouslyAllowed: boolean): void {
    if (previouslyAllowed === this.faceMotionAllowed) return
    this.#options.onFaceMotionChanged?.()
    this.#ui.setFaceMotionEnabled?.(this.faceMotionAllowed)
  }

  setConnectionIndicator(visible: boolean): void {
    if (this.#ui.setConnectionIndicator) {
      this.#ui.setConnectionIndicator(visible)
      return
    }
    const application = this.#ui.application
    if (
      application &&
      typeof application === 'object' &&
      'distribute' in application &&
      typeof application.distribute === 'function'
    ) {
      application.distribute('onConnectionIndicator', visible)
    }
  }

  useUI(ui: RobotUI) {
    if (ui === this.#ui) return
    this.detachDrawerBindings()
    this.#ui = ui
    this.#ui.setFaceMotionEnabled?.(this.faceMotionAllowed)
    this.rebuildDrawerBindings()
    this.#ui.update(0, this.#presentedFace())
  }

  #balloonHandle?: Disposable

  showBalloon(text: string, option: ShowBalloonOptions = {}) {
    this.#showBalloon(text, option)
    return this.#replaceBalloonHandle()
  }

  #showBalloon(text: string, option: BalloonLayout) {
    if (this.#balloon != null && sameBalloonOptions(this.#balloonOptions, option)) {
      const behavior = this.#balloon.behavior as SpeechBalloonBehavior | undefined
      if (behavior?.setText) {
        behavior.setText(this.#balloon, text)
        return
      }
    }
    this.#removeBalloon()
    this.#balloon = this.#ui.createBalloon?.(text, option) ?? new SpeechBalloon({ ...option, text })
    this.#balloonOptions = { ...option }
    this.#ui.addEffect(this.#balloon)
  }

  showBalloonLines(lines: readonly string[], option: ShowBalloonOptions = {}) {
    if (lines.length < 1 || lines.length > 8) throw new RangeError('1..8 balloon rows required')
    this.#showBalloon('', { ...option, rows: lines.length })
    const behavior = this.#balloon?.behavior as SpeechBalloonBehavior | undefined
    if (this.#balloon) behavior?.setLines?.(this.#balloon, lines)
    return this.#replaceBalloonHandle()
  }

  #replaceBalloonHandle(): Disposable {
    const previous = this.#balloonHandle
    const handle: Disposable = {
      [Symbol.dispose]: () => {
        if (this.#balloonHandle !== handle) return
        this.#balloonHandle = undefined
        this.#removeBalloon()
      },
    }
    this.#balloonHandle = handle
    previous?.[Symbol.dispose]()
    return handle
  }

  hideBalloon() {
    this.#balloonHandle?.[Symbol.dispose]()
  }

  #removeBalloon() {
    if (this.#balloon != null) {
      this.#ui.removeEffect(this.#balloon)
      this.#balloon = null
      this.#balloonOptions = null
    }
  }

  setColor(key: FaceThemeKey, r: number, g: number, b: number): void {
    this.#expression.setColor(key, r, g, b)
  }

  setEmotion(emotion: Emotion) {
    this.#expression.setEmotion(emotion)
  }

  openSceneExpression() {
    const previous = this.#sceneExpression
    const owner: { emotion?: Emotion } = {}
    this.#sceneExpression = owner
    if (previous?.emotion !== undefined) this.updateFace(0, true)
    return {
      set: (emotion: Emotion | undefined) => {
        if (this.#sceneExpression !== owner || owner.emotion === emotion) return
        owner.emotion = emotion
        this.updateFace(0, true)
      },
      close: () => {
        if (this.#sceneExpression !== owner) return
        this.#sceneExpression = undefined
        if (owner.emotion !== undefined) this.updateFace(0, true)
      },
    }
  }

  #presentedFace(): FaceState {
    const state = this.#expression.faceState
    const emotion = this.#sceneExpression?.emotion
    if (emotion === undefined) return state
    this.#sceneFaceState ??= createFaceState()
    copyFaceState(state, this.#sceneFaceState)
    this.#sceneFaceState.emotion = emotion
    return this.#sceneFaceState
  }

  setEyeOpen(key: FaceEyeKey, value: number) {
    if (!isNormalizedGain(value)) {
      throw new Error('value must be between 0 and 1')
    }
    this.#expression.setEyeOpen(key, value)
  }

  setMouthOpen(value: number) {
    if (!isMouthOpenRatio(value)) {
      throw new Error('value must be between 0 and 1')
    }
    this.#expression.setMouthOpen(value)
  }

  updateFace(interval: number, force = false) {
    if (this.#options.isPaused()) {
      return
    }

    const pose = this.#options.getPose()
    const gazePoint = this.#options.getGazePoint()
    this.#expression.projectGaze(gazePoint, pose)
    const dirty = this.#expression.consumeDirtyFlags()
    if (!force && dirty === ExpressionDirty.None) {
      return
    }

    this.#ui.update(interval, this.#presentedFace())
  }

  #drawerHandles = new Map<string, Disposable>()

  private addDrawerButton({
    key,
    label,
    callback,
    kind,
    initialState,
    value,
    options,
    icon,
  }: DrawerButtonSpec): Disposable {
    const previous = this.#drawerHandles.get(key)

    const spec = {
      key,
      label,
      callback,
      kind,
      initialState,
      value,
      options,
      icon,
    }
    const handle: Disposable = {
      [Symbol.dispose]: () => {
        if (this.#drawerHandles.get(key) !== handle) return
        this.#drawerHandles.delete(key)
        this.removeDrawerButton(key)
      },
    }
    this.#drawerHandles.set(key, handle)
    previous?.[Symbol.dispose]()
    this.#drawerButtonSpecs.set(key, spec)
    this.bindDrawerButton(spec)
    this.#ui.addDrawerButton({ key, label, kind, value, options, icon })
    if (initialState !== undefined) {
      this.setDrawerButtonState(key, initialState)
    }
    return handle
  }

  private bindDrawerButton({ key, callback }: DrawerButtonSpec): void {
    const runCallback = (value?: string) => {
      try {
        const result = callback(value)
        if (result && typeof (result as { catch?: (handler: (err: unknown) => void) => void }).catch === 'function') {
          ;(result as { catch: (handler: (err: unknown) => void) => void }).catch((err: unknown) => {
            trace(`[DrawerButton] callback rejected key=${key} err=${String(err)}\n`)
          })
        }
      } catch (err) {
        trace(`[DrawerButton] callback error key=${key} err=${String(err)}\n`)
      }
    }
    if (!this.#ui.bindDrawerAction(key, runCallback)) {
      trace(`[DrawerButton] skip binding key=${key}\n`)
    }
  }

  private removeDrawerButton(key: string): void {
    const handle = this.#drawerHandles.get(key)
    this.#drawerHandles.delete(key)
    handle?.[Symbol.dispose]()
    this.#drawerButtonSpecs.delete(key)
    this.#drawerButtonStates.delete(key)
    this.#ui.unbindDrawerAction(key)
    this.#ui.removeDrawerButton(key)
  }

  private clearDrawerButtons(): void {
    const handles = [...this.#drawerHandles.values()]
    this.#drawerHandles.clear()
    for (const handle of handles) handle[Symbol.dispose]()
    this.detachDrawerBindings()
    this.#drawerButtonSpecs.clear()
    this.#drawerButtonStates.clear()
    this.#ui.setDrawerButtons([])
  }

  private setDrawerButtonState(key: string, active: boolean): void {
    this.#drawerButtonStates.set(key, active)
    this.#ui.setDrawerButtonState(key, active)
  }

  private detachDrawerBindings(): void {
    for (const key of this.#drawerButtonSpecs.keys()) {
      this.#ui.unbindDrawerAction(key)
    }
  }

  private rebuildDrawerBindings(): void {
    const buttons: DrawerButtonViewSpec[] = []
    for (const spec of this.#drawerButtonSpecs.values()) {
      this.bindDrawerButton(spec)
      buttons.push({
        key: spec.key,
        label: spec.label,
        kind: spec.kind,
        value: spec.value,
        options: spec.options,
        icon: spec.icon,
      })
    }

    this.#ui.setDrawerButtons(buttons)
    for (const [key, active] of this.#drawerButtonStates) {
      this.#ui.setDrawerButtonState(key, active)
    }
  }
}
