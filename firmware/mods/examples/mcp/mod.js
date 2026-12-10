import WiFi from 'ecma-wifi'
import { EmotionNames, emotionFromName } from 'face-state'
import { MCPServerService } from 'mcp-server'
import { defineMod } from 'mod-kit'

const EMOTION_NAMES = EmotionNames
const MCP_PORT = 8080
const DRAWER_KEY = 'mcp-server:endpoint'

/** Wait for network readiness and return the MCP endpoint or an availability error. */
async function endpointMessage(context, server) {
  if (server.status === 'failed') {
    return `MCP server error:\n${server.error ?? 'failed to start'}`
  }

  try {
    const network = context.connectivity.network
    if (!network) {
      return 'MCP server unavailable:\nnetwork is not supported'
    }

    const ready = await network.ready
    if (ready.status !== 'connected') {
      return `MCP server unavailable:\n${ready.reason}`
    }

    const wifi = new WiFi({})
    let address
    try {
      address = wifi.address
    } finally {
      wifi.close()
    }
    if (!address) {
      return 'MCP server unavailable:\nIP address is not available'
    }
    return `MCP server:\nhttp://${address}:${MCP_PORT}/mcp`
  } catch (error) {
    return `MCP server unavailable:\n${String(error)}`
  }
}

export default defineMod({
  setup(context) {
    const mcpTools = [
      {
        name: 'set_emotion',
        description: 'Change robot facial expression/emotion',
        parameters: [
          {
            name: 'emotion',
            type: 'string',
            description: `Robot emotion. Available options: ${EMOTION_NAMES.join(', ')}`,
            required: true,
          },
        ],
        handler: (args) => {
          const emotion = args.emotion

          if (!emotion || typeof emotion !== 'string') {
            return 'Error: Emotion is required and must be a string'
          }

          const upperEmotion = emotion.toUpperCase()
          const nextEmotion = emotionFromName(upperEmotion)
          if (nextEmotion === undefined) {
            return `Error: Invalid emotion. Available options: ${EMOTION_NAMES.join(', ')}`
          }

          try {
            context.face.setEmotion(nextEmotion)
            return `Robot emotion changed to: ${upperEmotion}`
          } catch (error) {
            return `Error setting emotion: ${error}`
          }
        },
      },
      {
        name: 'say_message',
        description: 'Make robot speak a message',
        parameters: [
          {
            name: 'message',
            type: 'string',
            description: 'Text message for the robot to speak',
            required: true,
          },
        ],
        handler: async (args) => {
          const message = args.message

          if (!message || typeof message !== 'string') {
            return 'Error: Message is required and must be a string'
          }

          try {
            const result = await context.audio.say(message)
            if (result.ok) {
              return `Robot said: "${result.value}"`
            }
            return `Error speaking message: ${result.error.message}`
          } catch (error) {
            return `Error speaking message: ${error}`
          }
        },
      },
    ]

    const mcpServer = new MCPServerService({
      port: MCP_PORT,
      tools: mcpTools,
    })

    context.lifecycle.onClose(() => mcpServer.close())

    let endpointVisible = false
    let endpointRevision = 0
    let balloon
    context.ui.drawer.addDrawerButton({
      key: DRAWER_KEY,
      label: 'MCP Server',
      kind: 'toggle',
      initialState: false,
      callback: async () => {
        if (context.lifecycle.closed) return
        const revision = ++endpointRevision
        endpointVisible = !endpointVisible
        context.ui.drawer.setDrawerButtonState(DRAWER_KEY, endpointVisible)
        if (!endpointVisible) {
          balloon?.[Symbol.dispose]()
          balloon = undefined
          return
        }

        const message = await endpointMessage(context, mcpServer)
        if (!context.lifecycle.closed && revision === endpointRevision) balloon = context.ui.showBalloon(message)
      },
    })

    if (mcpServer.status === 'failed') {
      context.log.warn(`MCP Server failed to start: ${mcpServer.error ?? 'unknown error'}`)
    } else {
      context.log.info(`MCP Server listening on port ${MCP_PORT}`)
    }
  },
})
