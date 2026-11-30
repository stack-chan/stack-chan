import { exerciseConversation } from 'turn-scenario'

exerciseConversation().then(
  () => trace('ok\n'),
  (error) => {
    throw error
  },
)
