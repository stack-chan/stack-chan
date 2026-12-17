import loadPreferences, { ignoreModConfig, loadModConfig, loadPreferenceConfig } from 'loadPreference'
import Resource from 'Resource'
import System from 'embedded:system'
import { runContextCreatedBehaviors, type StackchanAppBehavior } from 'app-behavior'
import { resolveAppBehaviors } from 'app-behavior-resolver'
import defaultBehavior from 'app-default-behavior'
import { installLaunchShortcut, prepareAppLaunch } from 'app-launch'
import { type BootWiFiRecoveryStatus, startHostBootServices } from 'boot-services'
import type { Button, StackchanContext } from 'capabilities'
import { createStackchanContext, getHostDeviceEnvironment } from 'compose'
import { DOMAIN } from 'consts'
import { type StackchanDockRuntime, startStackchanDock } from 'dock'
import { prepareExperimentalMiniApps, registerExperimentalMiniApps } from 'experimental-mini-app-loader'
import { initializeLocalization } from 'localization'
import {
  decodeModHostApiVersion,
  isModHostApiCompatible,
  MOD_HOST_API_RESOURCE,
  STACKCHAN_HOST_API_VERSION,
} from 'mod-host-api'
import Modules from 'modules'
import { createRealtimeQoS, type RealtimeQoSAdapter, type RealtimeQoSPort } from 'realtime-qos'
import { type RuntimeInputConstructorParam, StackchanRuntimeInput } from 'runtime-input'
import {
  type StartupPhase,
  showStartupError,
  showStartupSplash,
  showWiFiConnectionStatus,
  showWiFiRecoveryChoice,
  startupErrorClass,
} from 'startup-splash'
import { applyTimezone } from 'timezone-settings'

type DeviceButton = {
  onChanged: (this: DeviceButton) => void
}

type GlobalEnvironment = {
  application?: ReturnType<typeof showStartupSplash>
  button?: Partial<Record<'a' | 'c', DeviceButton>> & Pick<NonNullable<RuntimeInputConstructorParam['button']>, 'power'>
}

const globalEnv = globalThis as typeof globalThis & GlobalEnvironment
const noopButtonHandler = () => undefined

function installPlatformInputBridge(): void {
  if (!Modules.has('wasm-button-bridge')) return
  const bridge = Modules.importNow('wasm-button-bridge') as { installWasmButtons?: () => void }
  bridge.installWasmButtons?.()
  trace('[main] installed WASM button bridge\n')
}

function loadAppBehaviors(): StackchanAppBehavior[] {
  trace('[main] checking mod override\n')
  return resolveAppBehaviors(Modules, defaultBehavior, (error) => {
    trace(`[main] MOD override unavailable: ${startupErrorClass(error)}\n`)
  })
}

function installModManagerShortcut(powerButton: Button | undefined): (() => void) | undefined {
  if (!powerButton || !Modules.has('mod-manager')) return
  return installLaunchShortcut(powerButton, async () => {
    try {
      const startModManager = Modules.importNow('mod-manager') as (
        application: ReturnType<typeof showStartupSplash>,
      ) => Promise<'back'>
      await startModManager(globalEnv.application ?? showStartupSplash())
      System.restart?.()
    } catch (error) {
      trace(`[mods] shortcut failed: ${startupErrorClass(error)}\n`)
    }
  })
}

function installStartupModManagerShortcut(): void {
  const power = globalEnv.button?.power
  if (!power || !Modules.has('mod-manager')) return
  const previous = power.onChanged
  const input = new StackchanRuntimeInput({ button: { power } })
  const button = input.button?.power
  if (previous) button?.subscribe(() => previous.call(power))
  installModManagerShortcut(button)
}

function waitForBootWiFiRecoveryChoice(status: BootWiFiRecoveryStatus): Promise<'retry' | 'offline'> {
  return new Promise((resolve) => {
    let resolved = false
    const previousAHandler = globalEnv.button?.a?.onChanged
    const previousCHandler = globalEnv.button?.c?.onChanged

    const restoreButtons = () => {
      if (globalEnv.button?.a) {
        globalEnv.button.a.onChanged = previousAHandler ?? noopButtonHandler
      }
      if (globalEnv.button?.c) {
        globalEnv.button.c.onChanged = previousCHandler ?? noopButtonHandler
      }
    }
    const choose = (choice: 'retry' | 'offline') => {
      if (resolved) return
      resolved = true
      restoreButtons()
      resolve(choice)
    }

    const server = status.sntpHost ? `\n${status.sntpHost}` : ''
    trace(`[network] ${status.message}${server}: ${status.reason}\n`)
    showWiFiRecoveryChoice({
      message: status.message,
      sntpHost: status.sntpHost,
      onRetry: () => choose('retry'),
      onOffline: () => choose('offline'),
    })
    if (globalEnv.button?.a) {
      globalEnv.button.a.onChanged = () => choose('retry')
    }
    if (globalEnv.button?.c) {
      globalEnv.button.c.onChanged = () => choose('offline')
    }
  })
}

function loadRealtimeQoS(): RealtimeQoSPort {
  if (Modules.has('stackchan/realtime-qos-adapter')) {
    try {
      const adapter = Modules.importNow('stackchan/realtime-qos-adapter') as RealtimeQoSAdapter
      return createRealtimeQoS(adapter)
    } catch {
      trace('[main] realtime QoS adapter unavailable\n')
    }
  }
  return createRealtimeQoS()
}

async function main() {
  trace('[main] start\n')
  let dockRuntime: StackchanDockRuntime | undefined
  let context: StackchanContext | undefined
  let phase: StartupPhase = 'initialization'
  try {
    const realtimeQoS = loadRealtimeQoS()
    try {
      realtimeQoS.prepare()
    } catch {
      trace('[main] realtime UI scheduling unavailable\n')
    }
    const hasMod = Modules.has('mod') || Modules.has('miniapp') || Modules.has('mod/config')
    const archiveHostApi = Resource.exists(MOD_HOST_API_RESOURCE)
      ? decodeModHostApiVersion(new Uint8Array(new Resource(MOD_HOST_API_RESOURCE)))
      : undefined
    const modCompatible = !hasMod || isModHostApiCompatible(STACKCHAN_HOST_API_VERSION, archiveHostApi)
    if (!modCompatible) {
      ignoreModConfig()
      trace(`[main] MOD host API incompatible; rebuild for host API ${STACKCHAN_HOST_API_VERSION}\n`)
    }
    dockRuntime = startStackchanDock(Modules, loadModConfig())
    if (dockRuntime) trace('[main] Stackchan Dock started\n')
    installPlatformInputBridge()
    initializeLocalization(loadPreferences(DOMAIN.ui).language)
    applyTimezone(loadPreferences(DOMAIN.time).timezone)

    trace('[main] loading app behaviors\n')
    const appBehaviors = modCompatible ? loadAppBehaviors() : [defaultBehavior]
    // Launch behaviors run before startHostBootServices so the splash screen is
    // visible while network setup blocks.
    phase = 'launch'
    const launch = await prepareAppLaunch(appBehaviors, modCompatible ? prepareExperimentalMiniApps : () => null)
    trace(`[main] onLaunch shouldCreateContext=${launch.shouldCreateContext}\n`)
    if (!launch.shouldCreateContext) {
      installStartupModManagerShortcut()
      const unownedDock = dockRuntime
      dockRuntime = undefined
      unownedDock?.close()
      return
    }
    const experimentalMiniApps = launch.prepared

    phase = 'network'
    const bootServices = startHostBootServices({
      wifi: {
        onStatusChanged: showWiFiConnectionStatus,
        promptRecoveryChoice: waitForBootWiFiRecoveryChoice,
      },
    })
    const networkReady = await bootServices.connectivity.network.ready
    trace(`[main] network ready: ${networkReady.status}\n`)
    let unsubscribeShortcut: (() => void) | undefined
    let otaService: { close?: () => void } | undefined
    phase = 'context'
    const preferences = loadPreferenceConfig()
    if (networkReady.status === 'connected' && Modules.has('start-ota')) {
      try {
        const { startHostOtaService } = Modules.importNow('start-ota') as {
          startHostOtaService: (options?: { key?: unknown; port?: unknown }) => { close?: () => void } | undefined
        }
        otaService = startHostOtaService({
          key: preferences.update?.key,
          port: preferences.update?.port,
        })
      } catch (error) {
        trace(`[ota] unavailable: ${startupErrorClass(error)}\n`)
      }
    }
    const ownedDock = dockRuntime
    context = createStackchanContext(preferences, {
      connectivity: bootServices.connectivity,
      remoteConversationSession: ownedDock?.remoteConversationSession,
      realtimeQoS,
      closeHandlers: [
        () => unsubscribeShortcut?.(),
        () => otaService?.close?.(),
        ...appBehaviors.map((behavior) => () => behavior.onClose?.()),
        ...(ownedDock ? [() => ownedDock.close()] : []),
      ],
    })
    phase = 'behavior'
    ownedDock?.onContextCreated(context)
    registerExperimentalMiniApps(experimentalMiniApps, context.ui.miniApps)
    trace('[main] app context created\n')
    await runContextCreatedBehaviors(appBehaviors, context, {
      device: getHostDeviceEnvironment(),
      config: preferences,
    })
    trace('[main] app behaviors ready\n')
    try {
      // CoreS3 realtime screen coalescing can miss Piu's first start; re-arm paint.
      ;(globalThis as typeof globalThis & { screen?: { start?: (ms: number) => void } }).screen?.start?.(16)
    } catch {
      // Optional on hosts without a screen timer patch.
    }
    unsubscribeShortcut = installModManagerShortcut(context.input.button?.power)
  } catch (error) {
    // A newer/disposed view during async cleanup owns its screen. Do not
    // replace it with an older startup attempt's failure.
    const failedApplication = globalEnv.application
    const failedBehavior = failedApplication?.behavior
    const failedContent = failedApplication?.first
    try {
      if (context) {
        const cleanup = await context.lifecycle.close()
        if (cleanup.ok === false) trace(`[main] cleanup error ${cleanup.error.code}\n`)
      } else dockRuntime?.close()
    } catch (closeError) {
      trace(`[main] cleanup error ${startupErrorClass(closeError)}\n`)
    }
    // Class stays on-screen; detail is serial-only (may mention hardware paths).
    trace(`[main] startup failed phase=${phase} error=${startupErrorClass(error)} detail=${error}\n`)
    if (
      globalEnv.application === failedApplication &&
      (!failedApplication ||
        (failedApplication.behavior === failedBehavior && failedApplication.first === failedContent))
    ) {
      try {
        showStartupError({ phase, error, onRestart: () => System.restart?.() })
        installStartupModManagerShortcut()
      } catch (displayError) {
        trace(`[main] startup error display failed ${startupErrorClass(displayError)}\n`)
      }
    }
    throw error
  }
}

void main().catch(() => undefined)
