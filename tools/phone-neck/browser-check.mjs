import assert from 'node:assert/strict'
import { spawn } from 'node:child_process'
import { access, mkdtemp, readFile, rm } from 'node:fs/promises'
import http from 'node:http'
import { tmpdir } from 'node:os'
import { join } from 'node:path'
import { setTimeout as sleep } from 'node:timers/promises'
import { signaling } from './server.mjs'

const candidates = [
  process.env.CHROME_PATH,
  process.env.PROGRAMFILES && join(process.env.PROGRAMFILES, 'Google/Chrome/Application/chrome.exe'),
  process.env['PROGRAMFILES(X86)'] && join(process.env['PROGRAMFILES(X86)'], 'Microsoft/Edge/Application/msedge.exe'),
  '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome',
  '/usr/bin/google-chrome',
  '/usr/bin/chromium',
].filter(Boolean)
let chrome
for (const candidate of candidates) {
  try {
    await access(candidate)
    chrome = candidate
    break
  } catch {}
}
if (!chrome) throw new Error('Set CHROME_PATH to a Chromium browser executable')

const callerToken = 'c'.repeat(32)
const deviceToken = 'd'.repeat(32)
const received = new Map()
const server = http.createServer(signaling({
  callerToken, deviceToken,
  onMetrics(id, samples) {
    received.set(id, [...(received.get(id) || []), ...samples])
  },
}))
await new Promise(resolve => server.listen(0, '127.0.0.1', resolve))
const base = 'http://127.0.0.1:' + server.address().port
const profile = await mkdtemp(join(tmpdir(), 'phone-neck-chromium-'))
const processHandle = spawn(chrome, [
  '--headless=new', '--disable-gpu', '--no-first-run', '--remote-debugging-port=0',
  '--user-data-dir=' + profile, '--use-fake-device-for-media-stream',
  '--use-fake-ui-for-media-stream', 'about:blank',
], { windowsHide: true, stdio: 'ignore' })
const exited = new Promise(resolve => processHandle.once('exit', resolve))
const sockets = []

async function until(label, read) {
  const deadline = Date.now() + 15000
  while (Date.now() < deadline) {
    const value = await read()
    if (value) return value
    await sleep(80)
  }
  throw new Error('Timed out waiting for ' + label)
}

async function tab(cdp, url) {
  const target = await (await fetch(cdp + '/json/new?' + encodeURIComponent(url), { method: 'PUT' })).json()
  const ws = new WebSocket(target.webSocketDebuggerUrl)
  sockets.push(ws)
  await new Promise(resolve => { ws.onopen = resolve })
  let id = 0
  const pending = new Map()
  ws.onmessage = event => {
    const message = JSON.parse(event.data)
    pending.get(message.id)?.(message)
  }
  async function send(method, params) {
    const current = ++id
    const result = new Promise(resolve => pending.set(current, resolve))
    ws.send(JSON.stringify({ id: current, method, params }))
    const timeout = AbortSignal.timeout(10000)
    const response = await Promise.race([result, new Promise((_, reject) => {
      timeout.addEventListener('abort', () => reject(new Error('CDP timeout ' + method + ' ' + (params.type || ''))), {once:true})
    })])
    pending.delete(current)
    if (response.error || response.result.exceptionDetails) {
      throw new Error(JSON.stringify(response.error || response.result.exceptionDetails))
    }
    return response.result
  }
  const evaluate = async expression => (await send('Runtime.evaluate', {
    expression, awaitPromise:true, returnByValue:true, userGesture:true,
  })).result.value
  evaluate.send = send
  return evaluate
}

async function device(path, method = 'GET', body) {
  const response = await fetch(base + '/api/' + path, {
    method, headers: { authorization: 'Bearer ' + deviceToken }, body: body && JSON.stringify(body),
  })
  assert.equal(response.status, 200)
  return response.json()
}

async function deviceOffer() {
  const pc = window.peer = new RTCPeerConnection()
  const stream = await navigator.mediaDevices.getUserMedia({ audio: true })
  pc.addTrack(stream.getAudioTracks()[0], stream)
  const dc = window.channel = pc.createDataChannel('oai-events')
  window.commands = []
  window.holds = []
  window.receipt = true
  window.acknowledge = true
  window.rejected = []
  window.pong = true
  window.pings = 0
  dc.onmessage = event => {
    const command = JSON.parse(event.data)
    if (command.type === 'ping') {
      window.pings++
      if (window.pong) dc.send(JSON.stringify({ type: 'pong', callId: command.callId }))
      return
    }
    if (command.type === 'end') return
    if (command.type === 'hold') {
      window.holds.push(command)
      return
    }
    window.commands.push(command)
    if (window.receipt) dc.send(JSON.stringify({ type: 'receipt', callId: command.callId, seq: command.seq, deviceTicks: performance.now() }))
    if (window.acknowledge) {
      const reason = window.rejected.shift()
      dc.send(JSON.stringify({ type: 'ack', callId: command.callId, seq: command.seq, applied: !reason, reason, deviceTicks: performance.now() }))
    }
  }
  await pc.setLocalDescription(await pc.createOffer())
  while (pc.iceGatheringState !== 'complete') await new Promise(resolve => setTimeout(resolve, 20))
  return pc.localDescription.sdp
}

let heartbeat
try {
  const port = await until('browser debugging port', async () => {
    try { return (await readFile(join(profile, 'DevToolsActivePort'), 'utf8')).split('\n')[0] }
    catch { return null }
  })
  const cdp = 'http://127.0.0.1:' + port
  const phone = await tab(cdp, base + '/#token=' + callerToken)
  const peer = await tab(cdp, base + '/')
  await until('call button', () => phone("!!document.querySelector('#call') && !location.hash"))
  await device('call')
  heartbeat = setInterval(() => device('call').catch(() => {}), 700)

  async function connect() {
    await phone("document.querySelector('#call').click()")
    const id = await until('ring', async () => (await device('call')).id)
    await device('call/' + id + '/accept', 'POST')
    const offer = await peer('(' + deviceOffer.toString() + ')()')
    await device('call/' + id + '/offer', 'POST', { sdp: offer })
    const answer = await until('answer', async () => (await device('call')).answer)
    await peer('peer.setRemoteDescription({type:"answer",sdp:' + JSON.stringify(answer) + '})')
    await until('neck controls', () => phone("!document.querySelector('#neck').disabled"))
    return id
  }

  const first = await connect()
  const key = type => phone("document.querySelector('[data-dir=up]').dispatchEvent(new KeyboardEvent('" + type + "',{key:'Enter'}))")
  await phone(`window.testQueuedBytes = 4096
    const descriptor = Object.getOwnPropertyDescriptor(RTCDataChannel.prototype, 'bufferedAmount')
    Object.defineProperty(RTCDataChannel.prototype, 'bufferedAmount', { configurable:true,
      get() { return window.testQueuedBytes ?? descriptor.get.call(this) }
    }); void 0`)
  await key('keydown')
  await key('keyup')
  assert.equal(await peer('commands.length'), 0)
  assert.equal(await phone("document.querySelector('#motion-error').hidden"), false)
  await phone('window.testQueuedBytes = 1')
  await peer("window.rejected = ['busy', 'rate']")
  await key('keydown')
  await until('direction retried after busy and rate', () => peer('commands.length >= 3'))
  await key('keyup')
  await until('release', () => peer("commands.at(-1)?.type === 'stop'"))
  await phone('window.testQueuedBytes = null')
  const commands = await peer('commands')
  assert.ok(commands.every((command, i) => command.seq === i + 1 && command.callId === first))
  assert.ok(commands.slice(0, -1).every(command => command.pan === 0 && command.tilt === 1))
  assert.equal(await phone("document.querySelector('#mute').click(); document.querySelector('#mute').getAttribute('aria-pressed')"), 'true')
  await until('bidirectional audio RTP', () => peer(`(async () => {
    const report = [...(await peer.getStats()).values()]
    return report.some(row => row.type === 'inbound-rtp' && row.packetsReceived > 0)
      && report.some(row => row.type === 'outbound-rtp' && row.packetsSent > 0)
  })()`))
  await until('motion and mute metrics', () => {
    const samples = received.get(first) || []
    return samples.some(sample => sample.event === 'ack' && sample.applied && sample.seq > 0)
      && samples.some(sample => sample.event === 'receipt' && sample.seq > 0 && Number.isFinite(sample.roundTripMs))
      && samples.some(sample => sample.event === 'mute' && sample.muted)
  })
  await phone("document.querySelector('#end').click()")
  await until('hangup', async () => (await device('call')).state === 'idle')
  await peer('peer.getSenders().forEach(sender => sender.track?.stop()); peer.close()')

  const gestures = await connect()
  await phone.send('Page.bringToFront', {})
  await phone.send('Emulation.setTouchEmulationEnabled', {enabled:true})
  const point = await phone(`(() => {
    const box = document.querySelector('[data-dir=up]').getBoundingClientRect()
    return { x:box.x + box.width / 2, y:box.y + box.height / 2 }
  })()`)
  async function tap(ms, ending = 'touchEnd') {
    await phone.send('Input.dispatchTouchEvent', {type:'touchStart', touchPoints:[point]})
    await sleep(ms)
    await phone.send('Input.dispatchTouchEvent', {type:ending, touchPoints:[]})
  }
  await tap(47, 'touchCancel')
  assert.equal(await peer('commands.length'), 0)
  await tap(47)
  await until('47ms tap received', () => peer('commands.length === 1'))
  await sleep(100)
  await peer('window.acknowledge = false')
  await tap(160)
  await until('160ms tap received', () => peer('commands.length === 2'))
  await tap(47)
  assert.deepEqual(await peer('commands.map(m => m.type)'), ['step', 'step'])
  await peer('channel.send(' + JSON.stringify(JSON.stringify({ type:'ack', callId:gestures, seq:2, applied:true })) + ')')
  await sleep(100)
  await key('keydown')
  await until('held direction after taps', () => peer("commands.at(-1).type === 'neck'"))
  await peer('channel.send(' + JSON.stringify(JSON.stringify({ type:'ack', callId:gestures, seq:3, applied:true })) + ')')
  await key('keyup')
  await until('hold released to stop', () => peer("commands.at(-1).type === 'stop'"))
  const stopSeq = await peer('commands.at(-1).seq')
  await sleep(2700)
  assert.equal(await phone("document.querySelector('#neck').disabled"), false)
  await peer('channel.send(' + JSON.stringify(JSON.stringify({ type:'ack', callId:gestures, seq:stopSeq, applied:true })) + ')')
  await sleep(100)
  assert.equal(await peer("commands.filter(m => m.type === 'stop').length"), 1)
  await key('keydown')
  await until('new hold', () => peer("commands.at(-1).type === 'neck'"))
  await key('keyup')
  await until('second hold stopped', () => peer("commands.filter(m => m.type === 'stop').length === 2"))
  await until('missing stop ACK motion lock', () => phone("document.querySelector('#neck').disabled"))
  assert.equal(await peer("commands.filter(m => m.type === 'stop').length"), 2)
  assert.equal((await device('call')).state, 'answered')
  await phone("document.querySelector('#end').click()")
  await until('tap test hangup', async () => (await device('call')).state === 'idle')
  await peer('peer.getSenders().forEach(sender => sender.track?.stop()); peer.close()')

  const second = await connect()
  assert.notEqual(first, second)
  assert.equal(await peer('commands.length'), 0)
  await peer('window.acknowledge = false; window.receipt = false')
  await key('keydown')
  await until('first unacknowledged command', () => peer('commands.length === 1'))
  await sleep(220)
  assert.equal(await peer('holds.length'), 0)
  await peer('channel.send(' + JSON.stringify(JSON.stringify({ type: 'receipt', callId: second, seq: 1 })) + ')')
  await until('renew received command', () => peer('holds.length >= 2'))
  assert.ok((await peer('holds')).every(msg => msg.callId === second && msg.seq === 1))
  await peer("channel.send(" + JSON.stringify(JSON.stringify({ type: 'ack', callId: first, seq: 1 })) + ")")
  await until('motion locked after missing ACK', () => phone("document.querySelector('#neck').disabled && !document.querySelector('#motion-error').hidden"))
  assert.equal((await device('call')).state, 'answered')
  await until('stop command on timeout', () => peer("commands.at(-1)?.type === 'stop'"))
  const holdsAtTimeout = await peer('holds.length')
  await peer('channel.send(' + JSON.stringify(JSON.stringify({ type: 'ack', callId: second, seq: 1 })) + ')')
  const before = await peer("(async () => [...(await peer.getStats()).values()].find(row => row.type === 'inbound-rtp').packetsReceived)()")
  await key('keyup')
  await key('keydown')
  await until('RTP continues with controls locked', () => peer("(async () => [...(await peer.getStats()).values()].find(row => row.type === 'inbound-rtp').packetsReceived > " + before + " + 5)()"))
  assert.equal(await phone("document.querySelector('#motion-error').hidden"), false)
  await until('motion timeout metric', () => received.get(second)?.some(sample => sample.event === 'motion-timeout' && sample.seq === 1))
  await until('late ACK metric', () => received.get(second)?.some(sample => sample.event === 'ack' && sample.seq === 1 && sample.late))
  assert.equal(await peer("commands.filter(command => command.type === 'neck').length"), 1)
  assert.equal(await peer('holds.length'), holdsAtTimeout)
  assert.equal(await phone("document.querySelector('#neck').disabled"), true)
  await phone("document.querySelector('#end').click()")
  await until('explicit hangup after motion timeout', async () => (await device('call')).state === 'idle')
  await peer('peer.getSenders().forEach(sender => sender.track?.stop()); peer.close()')
  const failed = await connect()
  await peer('window.acknowledge = false')
  await key('keydown')
  await until('hold before release', () => peer('holds.length > 0'))
  await sleep(1300)
  const atDeadline = await peer('holds.length')
  await sleep(220)
  assert.equal(await peer('holds.length'), atDeadline)
  assert.equal(await phone("document.querySelector('#neck').disabled"), false)
  await key('keyup')
  await until('stop after release', () => peer("commands.at(-1)?.type === 'stop'"))
  const releasedHolds = await peer('holds.length')
  await sleep(250)
  assert.equal(await peer('holds.length'), releasedHolds)
  await peer('channel.send(' + JSON.stringify(JSON.stringify({ type: 'ack', callId: failed, seq: 1, applied: false, reason: 'write' })) + ')')
  await until('explicit driver error', () => phone("!document.querySelector('#motion-error').hidden && document.querySelector('#motion-error').textContent.includes('サーボに指令を書き込めませんでした')"))
  assert.equal((await device('call')).state, 'answered')
  await phone("document.querySelector('#end').click()")
  await until('hangup following driver error', async () => (await device('call')).state === 'idle')
  await peer('peer.getSenders().forEach(sender => sender.track?.stop()); peer.close()')
  const third = await connect()
  assert.equal(await phone("document.querySelector('#motion-error').hidden"), true)
  assert.equal(await peer('commands.length'), 0)
  await until('first ping', () => peer('pings > 0'))
  clearInterval(heartbeat)
  const counts = () => peer(`(async () => {
    const report = [...(await peer.getStats()).values()]
    return {
      incoming: report.find(row => row.type === 'inbound-rtp')?.packetsReceived ?? 0,
      outgoing: report.find(row => row.type === 'outbound-rtp')?.packetsSent ?? 0,
      pings,
    }
  })()`)
  let previous = await counts()
  for (let i = 0; i < 4; i++) {
    await sleep(5000)
    const current = await counts()
    assert.ok(current.incoming > previous.incoming && current.outgoing > previous.outgoing)
    assert.ok(current.pings > previous.pings)
    assert.equal(await phone("document.querySelector('#neck').disabled"), false)
    previous = current
  }
  const events = new Set((received.get(third) || []).map(sample => sample.event))
  for (const name of ['call-start', 'channel-open', 'pong', 'inbound-rtp', 'outbound-rtp', 'ice-path']) {
    assert.ok(events.has(name), 'missing browser metric: ' + name)
  }
  await peer('window.pong = false')
  await peer('channel.send(' + JSON.stringify(JSON.stringify({ type: 'pong', callId: third + '-stale' })) + ')')
  await until('missing pong timeout', () => phone("document.querySelector('#status').textContent === '本体から10秒間応答がありませんでした'"))
  assert.equal(await phone("document.querySelector('#neck').disabled"), true)
  console.log('PASS 20s bidirectional RTP and ping/pong with no device HTTPS poll, missing pong ended call')
  console.log('PASS Chromium fake microphones: duplex RTP, hold/release, mute UI, hangup, fresh session, stale ACK rejection, motion-only ACK timeout, audio continues until hangup')
} finally {
  clearInterval(heartbeat)
  for (const ws of sockets) ws.close()
  processHandle.kill()
  await exited
  server.closeAllConnections()
  server.close()
  await rm(profile, { recursive: true, force: true, maxRetries: 10, retryDelay: 100 })
}
