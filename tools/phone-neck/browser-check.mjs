import assert from 'node:assert/strict'
import { spawn } from 'node:child_process'
import http from 'node:http'
import { fileURLToPath } from 'node:url'
import { setTimeout as sleep } from 'node:timers/promises'
import { signaling } from './server.mjs'
import { launchChrome, until } from './chromium.mjs'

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

let browser, heartbeat
try {
  browser = await launchChrome(['--use-fake-device-for-media-stream', '--use-fake-ui-for-media-stream'])
  const phone = await browser.tab(base + '/#token=' + callerToken)
  const peer = await browser.tab(base + '/')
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

  async function checkPcCaller(expectedSuccess, allControls = false) {
    const child = spawn(process.execPath, [fileURLToPath(new URL('./pc-caller.mjs', import.meta.url)), ...(allControls ? ['--all-controls'] : [])], {
      windowsHide:true, stdio:['ignore', 'pipe', 'pipe'], env:{
        ...process.env, PHONE_NECK_CALLER_URL:base + '/#token=' + callerToken,
        PHONE_NECK_TEST_AUDIO:'1', PHONE_NECK_PIN_CERT:'',
      },
    })
    let output = ''
    child.stdout.on('data', part => { output += part })
    child.stderr.on('data', part => { output += part })
    const exit = new Promise(resolve => child.once('exit', resolve))
    try {
      const id = await until('standalone PC caller ring', async () => (await device('call')).id)
      await device('call/' + id + '/accept', 'POST')
      const offer = await peer('(' + deviceOffer.toString() + ')()')
      if (!expectedSuccess) await peer("window.rejected = ['write']")
      await device('call/' + id + '/offer', 'POST', {sdp:offer})
      const answer = await until('standalone PC caller SDP answer', async () => (await device('call')).answer)
      await peer('peer.setRemoteDescription({type:"answer",sdp:' + JSON.stringify(answer) + '})')
      const code = await exit
      assert.ok(!output.includes(callerToken))
      assert.equal(code, expectedSuccess ? 0 : 1, output)
      if (expectedSuccess) assert.match(output, /"result":"PASS"/)
      else assert.match(output, /rejected held movement|No applied setpoint|Unexpected additional command|left stop ACK/)
      if (allControls) {
        const steps = await peer("commands.filter(m => m.type === 'step').map(m => [m.pan,m.tilt])")
        assert.deepEqual(steps, [[0,1],[0,-1]])
        const wire = await peer('commands')
        assert.ok(wire.every((m, i) => m.seq === i + 1 && m.callId === id))
        assert.ok(wire.some(m => m.type === 'yaw' && m.velocity === 1))
        assert.deepEqual(wire.slice(-2).map(m => m.type), ['yaw','stop'])
        const summary = JSON.parse(output.split(/\r?\n/).find(line => line.startsWith('{')))
        assert.equal(summary.controls.length, 6)
        assert.equal(summary.muteToggleVerified, true)
        assert.deepEqual((received.get(id) || []).filter(m => m.event === 'mute').map(m => m.muted), [true,false])
      } else assert.deepEqual(await peer('commands.filter(m => m.type === "yaw").every(m => m.velocity === 1)'), true)
      await until('standalone caller hangup', async () => (await device('call')).state === 'idle')
      await peer('peer.getSenders().forEach(sender => sender.track?.stop()); peer.close()')
    } finally {
      child.kill()
    }
  }
  await checkPcCaller(true)
  await checkPcCaller(false)
  await checkPcCaller(true, true)
  console.log('PASS standalone PC caller: duplex RTP, positive yaw/stop ACKs, nonzero exit for rejected setpoint')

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

  const yawCall = await connect()
  const yawKey = type => phone("document.querySelector('[data-dir=left]').dispatchEvent(new KeyboardEvent('" + type + "',{key:'Enter'}))")
  await peer('window.acknowledge = false')
  await yawKey('keydown')
  await until('four yaw setpoints without any ACK', () => peer("commands.filter(m => m.type === 'yaw').length >= 4"))
  await yawKey('keyup')
  await until('zero velocity on release', () => peer("commands.at(-1)?.type === 'stop'"))
  const yawCommands = await peer('commands')
  assert.ok(yawCommands.slice(0, -1).every((m, i) => m.seq === i + 1 && m.callId === yawCall && m.velocity === 1))
  await sleep(350)
  assert.equal(await peer('commands.length'), yawCommands.length)
  await peer('channel.send(' + JSON.stringify(JSON.stringify({type:'ack',callId:yawCall,seq:yawCommands.at(-1).seq,applied:true})) + ')')
  await sleep(100)
  await yawKey('keydown')
  await until('missing yaw feedback stops further setpoints', () => phone("document.querySelector('#neck').disabled"))
  await until('zero velocity on feedback loss', () => peer("commands.at(-1)?.type === 'stop' && commands.length > " + yawCommands.length))
  const afterTimeout = await peer('commands.length')
  await sleep(350)
  await yawKey('keyup')
  assert.equal(await peer('commands.length'), afterTimeout)
  await peer('channel.close()')
  await until('control channel closure stops motion', () => phone("document.querySelector('#neck').disabled && !document.querySelector('#motion-error').hidden"))
  assert.equal(await phone("document.querySelector('#end').disabled"), false)
  await phone("document.querySelector('#end').click()")
  await until('audio-only call hangup via signaling', async () => (await device('call')).state === 'idle')
  await peer('peer.getSenders().forEach(sender => sender.track?.stop()); peer.close()')

  const faultCall = await connect()
  await yawKey('keydown')
  await until('accepted yaw before servo fault', () => peer("commands.length >= 2"))
  const failedSeq = await peer('commands.at(-1).seq')
  const fault = {type:'yaw-fault',callId:faultCall,seq:failedSeq,reason:'write'}
  await peer('channel.send(' + JSON.stringify(JSON.stringify(fault)) + ')')
  await until('asynchronous yaw driver failure', () => phone("document.querySelector('#neck').disabled && document.querySelector('#motion-error').textContent.includes('サーボ')"))
  await until('zero after yaw driver failure', () => peer("commands.at(-1).type === 'stop'"))
  const faultCount = await peer('commands.length')
  await sleep(330)
  await yawKey('keyup')
  assert.equal(await peer('commands.length'), faultCount)
  assert.equal(await phone("document.querySelector('#end').disabled"), false)
  await phone("document.querySelector('#end').click()")
  await until('fault call hangup', async () => (await device('call')).state === 'idle')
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
  await peer('window.acknowledge = false; window.receipt = false')
  await tap(160)
  await until('160ms tap received', () => peer('commands.length === 2'))
  await sleep(1571)
  await peer('channel.send(' + JSON.stringify(JSON.stringify({ type:'receipt', callId:gestures, seq:2 })) + ')')
  await tap(47)
  await sleep(2600)
  assert.equal(await phone("document.querySelector('#neck').disabled"), false)
  assert.deepEqual(await peer('commands.map(m => m.type)'), ['step', 'step'])
  await peer('window.receipt = true')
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
  await peer("channel.send(" + JSON.stringify(JSON.stringify({ type: 'ack', callId: first, seq: 1, applied: true })) + ")")
  await until('motion locked after missing ACK', () => phone("document.querySelector('#neck').disabled && !document.querySelector('#motion-error').hidden"))
  assert.equal((await device('call')).state, 'answered')
  await until('stop command on timeout', () => peer("commands.at(-1)?.type === 'stop'"))
  const holdsAtTimeout = await peer('holds.length')
  await peer('channel.send(' + JSON.stringify(JSON.stringify({ type: 'ack', callId: second, seq: 1, applied: true })) + ')')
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
  await peer('window.acknowledge = true')
  await phone("document.querySelector('#retry-motion').click()")
  await until('same-call stop confirmed', () => phone("!document.querySelector('#neck').disabled"))
  assert.equal(await peer("commands.at(-1).type"), 'stop')
  await key('keyup')
  await key('keydown')
  await until('new gesture after recovery', () => peer("commands.at(-1).type === 'neck'"))
  await key('keyup')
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
  await until('explicit driver error', () => phone("!document.querySelector('#motion-error').hidden && document.querySelector('#motion-error').textContent.includes('サーボが指令を実行したか確認できませんでした')"))
  assert.equal((await device('call')).state, 'answered')
  await phone("document.querySelector('#end').click()")
  await until('hangup following driver error', async () => (await device('call')).state === 'idle')
  await peer('peer.getSenders().forEach(sender => sender.track?.stop()); peer.close()')
  const recovery = await connect()
  await peer('window.acknowledge = false')
  async function ackRecovery(seq, applied, reason) {
    await peer('channel.send(' + JSON.stringify(JSON.stringify({ type:'ack', callId:recovery, seq, applied, reason })) + ')')
  }
  await key('keydown')
  await until('held gesture before feedback error', () => peer('holds.length > 0'))
  await ackRecovery(1, false, 'feedback')
  await until('stop after rejected feedback', () => peer("commands.at(-1).type === 'stop'"))
  assert.equal(await phone("document.querySelector('#neck').disabled"), true)
  await ackRecovery(99, true)
  await key('keydown')
  assert.equal(await peer('commands.length'), 2)
  await ackRecovery(2, true)
  await until('positive stop permits new gesture', () => phone("!document.querySelector('#neck').disabled"))
  await phone("document.querySelector('[data-dir=up]').dispatchEvent(new KeyboardEvent('keydown',{key:'Enter',repeat:true}))")
  await sleep(400)
  await key('keyup')
  assert.deepEqual(await peer('commands.map(m => m.type)'), ['neck', 'stop'])
  await tap(47)
  await until('new manual step', () => peer("commands.at(-1).type === 'step'"))
  await ackRecovery(3, false, 'feedback')
  await until('second feedback recovery stop', () => peer("commands.at(-1).seq === 4"))
  await ackRecovery(4, false, 'write')
  await until('failed release remains locked', () => phone("document.querySelector('#neck').disabled && !document.querySelector('#retry-motion').hidden"))
  await ackRecovery(4, true)
  await tap(47)
  assert.equal(await phone("document.querySelector('#neck').disabled"), true)
  assert.equal(await peer('commands.length'), 4)
  await phone("document.querySelector('#end').click()")
  await until('feedback test hangup', async () => (await device('call')).state === 'idle')
  await peer('peer.getSenders().forEach(sender => sender.track?.stop()); peer.close()')
  const missingRelease = await connect()
  await peer('window.acknowledge = false')
  await tap(47)
  await until('step before lost stop ACK', () => peer("commands.at(-1)?.type === 'step'"))
  await peer('channel.send(' + JSON.stringify(JSON.stringify({ type:'ack', callId:missingRelease, seq:1, applied:false, reason:'feedback' })) + ')')
  await until('awaiting release that will time out', () => peer("commands.at(-1)?.type === 'stop'"))
  await until('lost release acknowledgement locks controls', () => phone("document.querySelector('#neck').disabled && !document.querySelector('#retry-motion').hidden"))
  await peer('channel.send(' + JSON.stringify(JSON.stringify({ type:'ack', callId:missingRelease, seq:2, applied:true })) + ')')
  await tap(47)
  assert.equal(await phone("document.querySelector('#neck').disabled"), true)
  assert.deepEqual(await peer('commands.map(m => m.type)'), ['step', 'stop'])
  await phone("document.querySelector('#end').click()")
  await until('lost release test hangup', async () => (await device('call')).state === 'idle')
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
  await until('missing pong timeout', () => phone("document.querySelector('#motion-error').textContent.includes('10秒間')"))
  assert.equal(await phone("document.querySelector('#neck').disabled"), true)
  const beforeLoss = await counts()
  await peer('channel.close()')
  await sleep(1200)
  const afterLoss = await counts()
  assert.ok(afterLoss.incoming > beforeLoss.incoming && afterLoss.outgoing > beforeLoss.outgoing)
  await phone("document.querySelector('#end').click()")
  await until('signaling hangup with closed channel', async () => (await device('call')).state === 'idle')
  console.log('PASS 20s duplex RTP; lost pong and closed control channel preserved media until signaling hangup')
  console.log('PASS Chromium fake microphones: duplex RTP, hold/release, mute UI, hangup, fresh session, stale ACK rejection, motion-only ACK timeout, audio continues until hangup')
} finally {
  clearInterval(heartbeat)
  await browser?.close()
  server.closeAllConnections()
  server.close()
}
