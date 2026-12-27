import type { StackchanAppBehavior, StackchanAppBehaviorOption } from 'app-behavior'
import { createScopedContext, lifecycleFailure, rollbackContext } from 'context-scope'
import type { CloseHandler } from 'owned-resources'
import { type AsyncResult, isErr, type Result } from 'stackchan-result'
import type { StackchanContext } from './capabilities.js'

export type { StackchanAppBehavior, StackchanAppBehaviorOption } from 'app-behavior'
export type ModCloseHandler = CloseHandler
export type ModBehavior = StackchanAppBehavior
export type ModBehaviorOption = StackchanAppBehaviorOption

export type ModScope = Readonly<{
  own(cleanup: CloseHandler): void
}>

export type ModSetup = (context: StackchanContext, option: StackchanAppBehaviorOption) => Promise<void> | void

export type ModDefinition = Readonly<{
  onLaunch?: StackchanAppBehavior['onLaunch']
  setup: ModSetup
}>

function isPromiseLike<T>(value: unknown): value is PromiseLike<T> {
  return (
    (typeof value === 'object' || typeof value === 'function') &&
    value !== null &&
    'then' in value &&
    typeof (value as { then?: unknown }).then === 'function'
  )
}

export function defineMod(spec: ModDefinition): StackchanAppBehavior {
  let active: StackchanContext | undefined

  return {
    ...(spec.onLaunch ? { onLaunch: spec.onLaunch } : {}),
    onContextCreated(context, option) {
      const host = context as StackchanContext & { createScopedContext?(): StackchanContext }
      const scoped = host.createScopedContext?.() ?? createScopedContext(context)
      active = scoped
      const rollback = async (error: unknown): Promise<never> => {
        await scoped.lifecycle.close()
        if (active === scoped) active = undefined
        throw error
      }
      try {
        const result = spec.setup(scoped, option)
        if (isPromiseLike<void>(result)) return Promise.resolve(result).catch(rollback)
      } catch (error) {
        if (rollbackContext(scoped.lifecycle)) {
          if (active === scoped) active = undefined
          throw error
        }
        return rollback(error)
      }
    },
    async onClose() {
      const scoped = active
      const result = await scoped?.lifecycle.close()
      if (active === scoped) active = undefined
      if (scoped && result?.ok === false) throw lifecycleFailure(scoped.lifecycle, result.error.message)
    },
  }
}

export type ModFeature<TDeps, TError> = (
  deps: TDeps,
  scope: ModScope,
) => Result<void, TError> | AsyncResult<void, TError>

export function composeFeatures<TDeps, TError>(
  deps: TDeps,
  scope: ModScope,
  features: readonly ModFeature<TDeps, TError>[],
  onFeatureError: (error: TError) => void,
): Promise<void> | void {
  const runFrom = (startIndex: number): Promise<void> | void => {
    for (let index = startIndex; index < features.length; index += 1) {
      const result = features[index](deps, scope)
      if (isPromiseLike<Result<void, TError>>(result)) {
        return Promise.resolve(result).then((resolved) => {
          if (isErr(resolved)) onFeatureError(resolved.error)
          return runFrom(index + 1)
        })
      }
      if (isErr(result)) onFeatureError(result.error)
    }
  }
  return runFrom(0)
}
