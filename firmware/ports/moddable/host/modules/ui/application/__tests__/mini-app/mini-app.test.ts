import { AppController } from 'app-controller'
import { ChatStatusBar } from 'chat-status-bar'
import config from 'mc/config'
import type { MiniAppContext } from 'mini-app'
import { Application, Container, type Container as PiuContainer } from 'piu/MC'
import { ScreenKind } from 'screen-coordinator'
import { assert, equal } from 'testing/assert'

trace('=== mini-app lifecycle test ===\n')

type TestAppBar = PiuContainer & {
  content(name: string): PiuContainer
}

type ViewBehavior = {
  main?: PiuContainer
  faceMain?: PiuContainer
  appBar?: TestAppBar
  drawerOpen?: boolean
}

type TestAppBarBehavior = {
  onFinished?: (container: PiuContainer) => void
}

function checkViewport(): PiuContainer {
  const viewport = viewBehavior.main as PiuContainer
  equal(viewport.x, appBar.x, 'viewport should align with the AppBar')
  equal(viewport.y, appBar.y + appBar.height, 'viewport should start below the AppBar')
  equal(viewport.width, appBar.width, 'viewport should span the safe width')
  equal(viewport.y + viewport.height, application.height - appBar.y, 'viewport should respect the bottom inset')
  return viewport
}

const application = new Application(
  {
    face: new Container(null, { left: 60, top: 60, width: 200, height: 120 }),
    appBar: new ChatStatusBar(),
  },
  { displayListLength: 4096, contents: [], Behavior: AppController },
)
const controller = application.behavior as AppController
const view = application.first as PiuContainer
const viewBehavior = view.behavior as ViewBehavior
const appBar = viewBehavior.appBar as TestAppBar
const appBarBehavior = appBar.behavior as TestAppBarBehavior
const appsButton = appBar.content('appsButton') as PiuContainer
const menuButton = appBar.content('menuButton') as PiuContainer
const backButton = appBar.content('backButton') as PiuContainer
const title = appBar.content('title') as unknown as { string?: string }
const inset = Number(config.screenSafeInset ?? 0)
equal(appBar.x, inset, 'AppBar should start at the left safe edge')
equal(appBar.y, inset, 'AppBar should start at the top safe edge')
equal(appBar.width, application.width - 2 * inset, 'AppBar should span the safe width')

let receivedContext: MiniAppContext | null = null
let behaviorDisposals = 0
const lifecycleCleanup: string[] = []
const unregister = controller.miniApps.register({
  id: 'test.lifecycle',
  title: 'Lifecycle',
  create(context) {
    receivedContext = context
    context.scope.own(() => lifecycleCleanup.push('first'))
    context.scope.own(() => lifecycleCleanup.push('second'))
    return new Container(null, {
      left: 0,
      right: 0,
      top: 0,
      bottom: 0,
      Behavior: class extends Behavior {
        onDispose() {
          behaviorDisposals += 1
        }
      },
    })
  },
})

assert(appsButton.visible === true, 'registering the first app should reveal the apps button')
assert(appsButton.active === true, 'registered-app button should accept touches')

appBarBehavior.onFinished?.(appBar)
assert(appBar.visible === false, 'AppBar timer should hide the entire AppBar')
assert(menuButton.visible === false, 'AppBar timer should hide the drawer button')
assert(appsButton.visible === false, 'AppBar timer should hide the apps button at the same time')
controller.onFaceTouch()
assert(viewBehavior.drawerOpen === false, 'face touch should reveal AppBar actions without opening the drawer')
assert(appBar.visible === true, 'face touch should reveal the entire AppBar')
assert(menuButton.visible === true, 'face touch should reveal the drawer button')
assert(appsButton.visible === true, 'face touch should reveal the apps button')
controller.onDrawerToggle()
assert(viewBehavior.drawerOpen === true, 'the revealed drawer button action should open the drawer')
controller.onDrawerClose()
assert(viewBehavior.drawerOpen === false, 'closing the drawer should restore the face interaction layer')
assert(menuButton.visible === true, 'closing the drawer should reveal AppBar actions again')
assert(appsButton.visible === true, 'closing the drawer should reveal the apps button again')

appsButton.delegate('onTouchBegan', 0, appsButton.x + 10, appsButton.y + 10)
appsButton.delegate('onTouchEnded', 0, appsButton.x + 10, appsButton.y + 10)
assert(viewBehavior.main !== viewBehavior.faceMain, 'launcher should replace the face main content')
const launcher = checkViewport().first as PiuContainer
const scroller = launcher.first as PiuContainer
const column = scroller.first as PiuContainer
const firstRow = column.first as PiuContainer
assert(firstRow.y >= appBar.y + appBar.height, 'the first menu item must clear the AppBar')
equal(firstRow.x, appBar.x, 'the menu should start inside the safe area')
assert(backButton.visible === true, 'launcher should show the host-owned back button')
equal(title.string, 'ミニアプリ', 'launcher should set the AppBar title')

firstRow.delegate('onTouchBegan', 0, firstRow.x + 10, firstRow.y + 10)
firstRow.delegate('onTouchEnded', 0, firstRow.x + 10, firstRow.y + 10)
assert(receivedContext, 'mini app factory should receive its context')
const context = receivedContext as unknown as MiniAppContext
const mounted = checkViewport().first as PiuContainer
equal(context.width, mounted.width, 'mini app width should match its actual content')
equal(context.height, mounted.height, 'mini app height should match its actual content')
assert(Object.isFrozen(context), 'mini app context should be immutable')
assert(Object.isFrozen(context.scope), 'mini app scope should be immutable')
equal(title.string, 'Lifecycle', 'running mini app should set its title')

controller.onMiniAppBack()
equal(viewBehavior.main, viewBehavior.faceMain, 'back should restore the preserved face main content')
equal(behaviorDisposals, 1, 'back should invoke content onDispose exactly once')
equal(lifecycleCleanup.join(','), 'second,first', 'back should clean up resources in reverse registration order')
context.scope.own(() => lifecycleCleanup.push('late'))
equal(lifecycleCleanup.join(','), 'second,first,late', 'registering after exit should clean up immediately')
lifecycleCleanup.length = 0
assert(backButton.visible === false, 'face mode should hide the back button')

controller.showMiniAppLauncher()
assert(controller.launchMiniApp('test.lifecycle'), 'mini app should be recreated after it was destroyed')
unregister()
equal(viewBehavior.main, viewBehavior.faceMain, 'unregistering an active app should return to the face')
equal(behaviorDisposals, 2, 'active unregister should dispose content')
equal(lifecycleCleanup.join(','), 'second,first', 'active unregister should clean up resources in reverse order')
assert(appsButton.visible === false, 'unregistering the last app should hide the apps button')

controller.miniApps.register({ id: 'test.other', title: 'Other', create: () => new Container() })
controller.showMiniAppLauncher()
assert(!controller.launchMiniApp('missing'), 'unknown mini app ids should be rejected')
assert(viewBehavior.main !== viewBehavior.faceMain, 'an unknown id should leave the launcher visible')
equal(title.string, 'ミニアプリ', 'an unknown id should preserve the launcher AppBar')

const throwCleanup: string[] = []
controller.miniApps.register({
  id: 'test.create-throws',
  title: 'Create throws',
  create({ scope }) {
    scope.own(() => throwCleanup.push('first'))
    scope.own(() => throwCleanup.push('second'))
    throw new Error('test create failure')
  },
})
assert(!controller.launchMiniApp('test.create-throws'), 'a throwing factory should fail to launch')
equal(throwCleanup.join(','), 'second,first', 'a throwing factory should roll back resources in reverse order')

const closeCleanup: string[] = []
controller.miniApps.register({
  id: 'test.create-closes',
  title: 'Create closes',
  create({ close, scope }) {
    scope.own(() => closeCleanup.push('first'))
    close()
    scope.own(() => closeCleanup.push('second'))
    return new Container()
  },
})
assert(controller.launchMiniApp('test.create-closes'), 'a factory that closes itself should finish successfully')
equal(viewBehavior.main, viewBehavior.faceMain, 'closing during create should restore the face')
equal(closeCleanup.join(','), 'second,first', 'closing during create should roll back resources in reverse order')

let closeOnEntry: (() => void) | undefined
let entryDisposals = 0
controller.miniApps.register({
  id: 'test.close-on-entry',
  title: 'Close on entry',
  create(context) {
    closeOnEntry = context.close
    context.scope.own(() => {
      entryDisposals += 1
    })
    return new Container()
  },
})
const unsubscribeEntry = controller.subscribeScreenChange((next) => {
  if (next.appId === 'test.close-on-entry') closeOnEntry?.()
})
assert(controller.launchMiniApp('test.close-on-entry'), 'the app with an entry-triggered close should be created')
unsubscribeEntry()
equal(viewBehavior.main, viewBehavior.faceMain, 'close during the entry notification should restore the face')
assert(controller.isFaceForeground, 'an entry-triggered close should restore Face foreground state')
equal(entryDisposals, 1, 'close during the entry notification should revoke scoped resources')

const exitCleanup: string[] = []
controller.miniApps.register({
  id: 'test.listener-error',
  title: 'Listener error',
  create(context) {
    context.scope.own(() => {
      exitCleanup.push('resource')
    })
    return new Container(null, {
      Behavior: class extends Behavior {
        onDispose() {
          exitCleanup.push('content')
        }
      },
    })
  },
})
assert(controller.launchMiniApp('test.listener-error'), 'the app with an exit listener should launch')
const unsubscribeThrowing = controller.subscribeScreenChange(() => {
  throw new Error('test screen listener failure')
})
let sawFace = false
const unsubscribeFace = controller.subscribeScreenChange((next) => {
  sawFace = next.kind === ScreenKind.Face
})
controller.onMiniAppBack()
unsubscribeThrowing()
unsubscribeFace()
assert(sawFace, 'a failing listener should not prevent notifying the next screen listener')
equal(viewBehavior.main, viewBehavior.faceMain, 'a failing listener should not prevent returning to Face')
equal(exitCleanup.join(','), 'content,resource', 'a failing listener should not skip app cleanup')

let customScreenClosed = 0
let customBehaviorDisposed = 0
const customScreen = new Container(null, {
  left: 0,
  right: 0,
  top: 0,
  bottom: 0,
  Behavior: class extends Behavior {
    onDispose() {
      customBehaviorDisposed += 1
    }
  },
})
const closeCustomScreen = controller.setMain(customScreen, {
  onClose() {
    customScreenClosed += 1
  },
})
assert(viewBehavior.main === customScreen, 'setMain should display the custom main screen')
equal(customScreen.x, appBar.x, 'MOD screen should respect the horizontal inset')
equal(customScreen.y, appBar.y, 'MOD screen should start at the safe origin')
equal(customScreen.width, appBar.width, 'MOD screen should fill the safe width')
equal(customScreen.height, application.height - 2 * appBar.y, 'MOD screen should fill the safe height')
closeCustomScreen()
closeCustomScreen()
equal(viewBehavior.main, viewBehavior.faceMain, 'setMain cleanup handle should restore the face')
equal(customScreenClosed, 1, 'setMain onClose should run once when closed via handle')
equal(customBehaviorDisposed, 1, 'setMain content onDispose should run once when closed via handle')
equal(viewBehavior.faceMain?.width, application.width, 'restored face should retain full physical width')
equal(viewBehavior.faceMain?.height, application.height, 'restored face should retain full physical height')

let replacedScreenClosed = 0
controller.setMain(new Container(), () => {
  replacedScreenClosed += 1
})
controller.showMiniAppLauncher()
equal(replacedScreenClosed, 1, 'opening the mini-app launcher should notify the displaced main screen')
controller.showFace()

const closeOrder: string[] = []
const followUpScreen = new Container()
let closeFollowUp: (() => void) | undefined
controller.setMain(new Container(), () => {
  closeOrder.push('first')
  closeFollowUp = controller.setMain(followUpScreen, () => {
    closeOrder.push('follow-up')
  })
})
const closeReplacement = controller.setMain(new Container(), () => {
  closeOrder.push('replacement')
})
equal(viewBehavior.main, followUpScreen, 'setMain called by onClose should display the requested follow-up screen')
closeReplacement()
equal(viewBehavior.main, followUpScreen, 'a displaced screen handle should leave the follow-up screen open')
closeFollowUp?.()
closeFollowUp?.()
equal(closeOrder.join(','), 'first,replacement,follow-up', 'each displayed screen should close exactly once')
equal(viewBehavior.main, viewBehavior.faceMain, 'closing the follow-up should restore the face')

let dismissedOnShow = 0
const closeDismissedScreen = controller.setMain(
  new Container(null, {
    Behavior: class extends Behavior {
      onShow() {
        controller.showFace()
      }
    },
  }),
  () => {
    dismissedOnShow += 1
  },
)
equal(viewBehavior.main, viewBehavior.faceMain, 'showFace called by onShow should restore the face')
assert(controller.isFaceForeground, 'the visible face should resume its foreground updates')
equal(dismissedOnShow, 1, 'the screen dismissed during onShow should close exactly once')
closeDismissedScreen()
closeDismissedScreen()
equal(dismissedOnShow, 1, 'a cleanup handle for the dismissed screen should be idempotent')

let closedReplacement = 0
const screenOpenedInHide = new Container()
controller.setMain(
  new Container(null, {
    Behavior: class extends Behavior {
      onHide() {
        controller.setMain(screenOpenedInHide)
      }
    },
  }),
)
controller.setMain(new Container(), () => {
  closedReplacement += 1
})
equal(viewBehavior.main, screenOpenedInHide, 'setMain called by onHide should display the requested screen')
equal(closedReplacement, 1, 'the screen displaced by an onHide request should close')
controller.showFace()

const successor = new Container()
controller.setMain(new Container(), () => {
  controller.showFace()
})
const closeSuccessor = controller.setMain(successor)
equal(viewBehavior.main, successor, 'an onClose face request should apply only to the departing screen')
closeSuccessor()

const sameContent = new Container()
controller.setMain(sameContent, () => {
  controller.showFace()
})
const closeSameContent = controller.setMain(sameContent)
equal(viewBehavior.main, sameContent, 'a successor may reuse the departing screen content')
closeSameContent()

controller.miniApps.register({
  id: 'test.departing',
  title: 'Departing',
  create({ scope }) {
    scope.own(() => {
      controller.exitMiniApp()
      controller.showFace()
    })
    return new Container()
  },
})
assert(controller.launchMiniApp('test.departing'), 'the departing app should launch')
assert(controller.launchMiniApp('test.other'), 'the successor app should launch')
equal(title.string, 'Other', 'a departing app must not close the successor')
assert(!controller.isFaceForeground, 'the successor app should remain visible')
controller.showFace()

let nestedLaunch: boolean | undefined
let nestedCreates = 0
controller.miniApps.register({
  id: 'test.nested',
  title: 'Nested',
  create() {
    nestedCreates += 1
    return new Container()
  },
})
controller.setMain(new Container(), () => {
  nestedLaunch = controller.launchMiniApp('test.nested')
})
const closeNestedReplacement = controller.setMain(new Container())
equal(nestedLaunch, false, 'a nested launch must not report that an app started')
equal(nestedCreates, 0, 'a rejected nested launch must not run later')
closeNestedReplacement()

const afterFailingHook = new Container()
let closedAfterFailure = 0
controller.setMain(
  new Container(null, {
    Behavior: class extends Behavior {
      onHide() {
        controller.setMain(afterFailingHook)
        throw new Error('test onHide failure')
      }
    },
  }),
)
controller.setMain(new Container(), () => {
  closedAfterFailure += 1
})
equal(viewBehavior.main, afterFailingHook, 'a failing onHide must not prevent its queued screen request')
equal(closedAfterFailure, 1, 'screen replacement after a failing onHide should close its predecessor')
controller.showFace()

let closedFailingShow = 0
controller.setMain(
  new Container(null, {
    Behavior: class extends Behavior {
      onShow() {
        controller.showFace()
        throw new Error('test onShow failure')
      }
    },
  }),
  () => {
    closedFailingShow += 1
  },
)
equal(viewBehavior.main, viewBehavior.faceMain, 'a failing onShow must not prevent its queued close request')
equal(closedFailingShow, 1, 'a screen with a failing onShow must still close exactly once')

trace('@@STACKCHAN_TEST:PASS@@\n')
