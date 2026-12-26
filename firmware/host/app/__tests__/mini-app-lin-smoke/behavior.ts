import type { Container as PiuContainer, Content as PiuContent, Label as PiuLabel, Port as PiuPort } from 'piu/MC'
import Timer from 'timer'

type SmokeContext = {
  ui: {
    controller: {
      application: {
        first: PiuContainer | null
      }
    }
  }
}

type SmokeBehavior = {
  onContextCreated?: (context: SmokeContext) => Promise<void> | void
}

type TapBehavior = {
  onTouchBegan?: (content: PiuContent, id: number, x: number, y: number) => void
  onTouchEnded?: (content: PiuContent, id: number, x: number, y: number) => void
}

type GameBehavior = TapBehavior & { readonly jumping?: boolean; readonly score?: number }

type NamedContainer = PiuContainer & {
  content(name: string): PiuContainer
}

type ViewBehavior = {
  main?: PiuContainer
  faceMain?: PiuContainer
  appBar?: NamedContainer
}

type PositionedContainer = PiuContainer & {
  coordinates?: { top?: number }
  top?: number
}

function assert(condition: unknown, message: string): asserts condition {
  if (!condition) {
    trace(`[MiniApp Lin Smoke] FAIL: ${message}\n`)
    throw new Error(`[MiniApp Lin Smoke] ${message}`)
  }
}

function wait(milliseconds: number): Promise<void> {
  return new Promise((resolve) => Timer.set(() => resolve(), milliseconds))
}

function tap(content: PiuContent, x = 1, y = 1): void {
  const behavior = content.behavior as TapBehavior | undefined
  assert(behavior?.onTouchEnded, 'target is not a tappable Piu control')
  behavior.onTouchBegan?.(content, 0, x, y)
  behavior.onTouchEnded(content, 0, x, y)
}

function topOf(content: PiuContainer): number {
  const positioned = content as PositionedContainer
  return positioned.coordinates?.top ?? positioned.top ?? 0
}

export async function runMiniAppSmoke(context: SmokeContext): Promise<void> {
  const controller = context.ui.controller
  const application = controller.application
  const view = application.first as PiuContainer
  const viewBehavior = view.behavior as ViewBehavior
  const faceMain = viewBehavior.faceMain
  const appBar = viewBehavior.appBar
  assert(faceMain && appBar, 'host FaceView and AppBar must be available')

  const appsButton = appBar.content('appsButton') as PiuContainer
  const backButton = appBar.content('backButton') as PiuContainer
  const title = appBar.content('title') as unknown as { string?: string }
  assert(appsButton.visible && appsButton.active, 'external archive registration must expose the Apps button')

  async function launch(id: string, appTitle: string): Promise<PiuContainer> {
    tap(appsButton)
    await wait(32)
    const launcherViewport = viewBehavior.main
    assert(launcherViewport && launcherViewport !== faceMain, 'Apps button must open the launcher')
    assert(topOf(launcherViewport) === 44, 'launcher must remain below the AppBar')
    assert(backButton.visible && backButton.active, 'launcher must expose the host-owned Back button')
    assert(String(title.string) === 'ミニアプリ', 'launcher must set its AppBar title')

    const launcher = launcherViewport.first as PiuContainer | null
    const scroller = launcher?.first as PiuContainer | null
    const column = scroller?.first as NamedContainer | null
    const sampleButton = column?.content(`miniApp:${id}`)
    assert(sampleButton, `launcher must list ${id}`)

    tap(sampleButton)
    await wait(320)
    const appViewport = viewBehavior.main
    assert(
      appViewport && appViewport !== launcherViewport && appViewport !== faceMain,
      `${id} must replace the launcher`,
    )
    assert(topOf(appViewport) === 44, `${id} must remain below the AppBar`)
    assert(backButton.visible && backButton.active, 'running app must retain the host-owned Back button')
    assert(String(title.string) === appTitle, `${id} must set its AppBar title`)
    const root = appViewport.first as PiuContainer | null
    assert(root, `${id} must mount its content`)
    return root
  }

  async function checkExit(): Promise<void> {
    await wait(32)
    assert(viewBehavior.main === faceMain, 'exit must restore FaceView')
    assert(!backButton.visible && !backButton.active, 'FaceView must hide the mini-app Back button')
    assert(appsButton.visible && appsButton.active, 'registered mini apps must remain available after exit')
  }

  const jump = await launch('sample.stackchan-jump', 'ｽﾀｯｸﾁｬﾝ JUMP')
  const jumpPort = jump.first as PiuPort | null
  assert(jumpPort?.active, 'JUMP must mount an active Piu Port')
  const gameBehavior = jumpPort.behavior as GameBehavior | undefined
  assert(gameBehavior?.score === 0, 'JUMP must start with a zero score')
  tap(jumpPort)
  assert(gameBehavior.jumping === true, 'tapping the game area must make Stack-chan jump')
  await wait(80)
  tap(backButton)
  await checkExit()

  const catchGame = await launch('sample.stackchan-catch', 'ｽﾀｯｸﾁｬﾝ CATCH')
  const catchPort = catchGame.first as PiuPort | null
  assert(catchPort?.active, 'CATCH must mount an active Piu Port')
  tap(catchPort, catchPort.width / 2)
  assert(catchPort.running, 'tapping the center lane must start CATCH')
  tap(backButton)
  await checkExit()
  assert(!catchPort.running, 'exiting CATCH must stop its timer')

  const playground = await launch('sample.ui-playground', 'UI Playground')
  const choices = playground.first as PiuContainer
  const forest = choices.content('choice:Forest')
  const noticeArea = choices.content('notice-area') as PiuContainer | undefined
  const actions = choices.content('actions') as PiuContainer | undefined
  const exit = actions?.content('app:close')
  assert(forest && exit, 'UI Playground must expose its choice and Exit controls')
  tap(forest)
  assert(noticeArea?.content('notice')?.visible, 'choosing a theme must show a notification')
  tap(exit)
  await checkExit()

  const check = await launch('sample.touch-check', 'Touch Check')
  const surface = check.content('surface') as PiuPort | undefined
  const readout = check.content('readout') as PiuContainer | undefined
  assert(surface?.active && readout, 'Touch Check must mount an active surface with a readout')
  const y = surface.y + surface.height - 1
  tap(surface, surface.x + 1, y)
  const yValue = readout.content('y') as PiuLabel
  assert(yValue.string === `Y ${y}`, 'Touch Check must report screen coordinates through the readout')
  tap(backButton)
  await checkExit()
  trace('[MiniApp Lin Smoke] mini-app interactions ok\n')
}

const behavior: SmokeBehavior = {
  async onContextCreated(context) {
    await runMiniAppSmoke(context)
    trace('[MiniApp Lin Smoke] ok\n')
  },
}

export default behavior
