import type { StackchanAppBehavior, StackchanAppBehaviorOption } from 'app-behavior'
import type { StackchanContext } from 'capabilities'

export const onClose: NonNullable<StackchanAppBehavior['onClose']>
export const onContextCreated: NonNullable<StackchanAppBehavior['onContextCreated']>
export function setupDefaultBehavior(
  robot: StackchanContext,
  options: StackchanAppBehaviorOption,
  lookAroundButton?: boolean,
): Promise<void> | void
