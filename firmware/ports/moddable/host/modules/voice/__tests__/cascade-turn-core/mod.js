import { exerciseConversation } from 'turn-scenario'

export async function onLaunch() {
  try {
    await exerciseConversation()
    trace('normal host conversation: passed\n')
  } catch (error) {
    trace(`normal host conversation: failed (${error})\n`)
  }
  return false
}
