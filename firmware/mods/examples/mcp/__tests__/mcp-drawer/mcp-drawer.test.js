import { setIPAddress } from 'ecma-wifi'
import { closedServers, setMCPServerResult } from 'mcp-server'
import mod from 'mod'
import { assert, equal } from 'testing/assert'

function createContext(ready = { status: 'connected' }) {
  const buttons = []
  const states = []
  const balloons = []
  let hidden = 0
  const context = {
    connectivity: {
      network: {
        ready: Promise.resolve(ready),
      },
    },
    ui: {
      drawer: {
        addDrawerButton(button) {
          buttons.push(button)
        },
        setDrawerButtonState(key, active) {
          states.push([key, active])
        },
      },
      showBalloon(message) {
        balloons.push(message)
        return { [Symbol.dispose]: () => hidden++ }
      },
    },
    face: {
      setEmotion() {},
    },
    audio: {
      say() {
        return Promise.resolve({ success: true, value: 'ok' })
      },
    },
  }
  return {
    context,
    buttons,
    states,
    balloons,
    get hidden() {
      return hidden
    },
  }
}

async function runTest() {
  setMCPServerResult('running')
  setIPAddress('192.168.7.146')
  const connected = createContext()
  mod.onContextCreated(connected.context)
  equal(connected.buttons.length, 1, 'MCP MOD should register one drawer button')
  const button = connected.buttons[0]
  equal(button.key, 'mcp-server:endpoint', 'drawer button should have a stable key')
  equal(button.kind, 'toggle', 'endpoint control should be a toggle')
  equal(button.initialState, false, 'endpoint balloon should start hidden')

  await button.callback()
  equal(connected.states[0][1], true, 'first toggle should become active')
  equal(
    connected.balloons[0],
    'MCP server:\nhttp://192.168.7.146:8080/mcp',
    'connected server should show its MCP endpoint',
  )
  await button.callback()
  equal(connected.states[1][1], false, 'second toggle should become inactive')
  equal(connected.hidden, 1, 'second toggle should hide the endpoint balloon')

  await mod.onClose()
  equal(closedServers, 1, 'disposal should close the MCP listener')

  setMCPServerResult('running')
  const offline = createContext({ status: 'failed', reason: 'connection failed' })
  mod.onContextCreated(offline.context)
  await offline.buttons[0].callback()
  equal(
    offline.balloons[0],
    'MCP server unavailable:\nconnection failed',
    'offline server should show the network failure',
  )
  await mod.onClose()

  const rejected = createContext()
  rejected.context.connectivity.network.ready = Promise.reject(new Error('Wi-Fi initialization failed'))
  mod.onContextCreated(rejected.context)
  await rejected.buttons[0].callback()
  assert(rejected.balloons[0].includes('Wi-Fi initialization failed'), 'network readiness rejection should be visible')
  await mod.onClose()

  setMCPServerResult('failed', 'port already in use')
  const failed = createContext()
  mod.onContextCreated(failed.context)
  await failed.buttons[0].callback()
  equal(failed.balloons[0], 'MCP server error:\nport already in use', 'listener failure should be visible')
  await mod.onClose()

  setMCPServerResult('running')
  setIPAddress(undefined)
  const missingAddress = createContext()
  mod.onContextCreated(missingAddress.context)
  await missingAddress.buttons[0].callback()
  assert(missingAddress.balloons[0].includes('IP address is not available'), 'missing IP address should be visible')
  await mod.onClose()

  const closing = createContext()
  let connect
  closing.context.connectivity.network.ready = new Promise((resolve) => {
    connect = resolve
  })
  mod.onContextCreated(closing.context)
  const showing = closing.buttons[0].callback()
  await mod.onClose()
  connect({ status: 'connected' })
  await showing
  equal(closing.balloons.length, 0, 'disposed MOD should ignore pending endpoint lookup')

  trace('@@STACKCHAN_TEST:PASS@@\n')
}

runTest().catch((error) => {
  trace('@@STACKCHAN_TEST:FAIL@@\n')
  trace(`MCP drawer test failed: ${String(error)}\n`)
  throw error
})
