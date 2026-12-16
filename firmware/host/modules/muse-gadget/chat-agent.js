// @ts-check
/**
 * Use the CascadedConversation Agent boundary, not a stateless LLM: Muse owns
 * history and task execution in a dedicated side chat. Only send the latest
 * transcript. The caller opens one authenticated session per conversation,
 * closes it on disposal and supplies STT and TTS independently.
 * @param {{send: (body: {message: string}, scope: import('stackchan/voice/contracts').Scope) =>
 *   Promise<{status: 'completed' | 'incomplete', messages: {id: string, text: string}[]}>}} session
 * @returns {import('stackchan/voice/contracts').Agent}
 */
export function createMuseChatAgent(session) {
  return {
    capabilities: { image: false },
    async run({ input, turnId }, { signal }) {
      const message = input[input.length - 1]
      if (message?.type !== 'message' || message.role !== 'user' || !message.content.length) throw unsupported()
      const parts = message.content.map((item) => {
        if (item.type !== 'input_text' || typeof item.text !== 'string') throw unsupported()
        return item.text
      })
      const result = await session.send({ message: parts.join('\n') }, { signal })
      /** @type {import('stackchan/voice/contracts').OutputMessage[]} */
      const output = result.messages.map(({ id, text }) => ({
        type: 'message',
        id,
        role: 'assistant',
        content: [{ type: 'output_text', text }],
      }))
      return { status: result.status, response: { id: turnId, status: result.status, output }, appended: output }
    },
  }
}

function unsupported() {
  return Object.assign(new Error('Muse accepts the latest user text only'), { code: 'unsupported_capability' })
}
