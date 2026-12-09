import { createHash, X509Certificate } from 'node:crypto'
import { readFile } from 'node:fs/promises'
import { isIP } from 'node:net'
import tls from 'node:tls'
import { setTimeout as sleep } from 'node:timers/promises'
import { launchChrome, until } from './chromium.mjs'

async function certificatePin(url, path) {
  const expected = new X509Certificate(await readFile(path))
  const host = url.hostname.replace(/^\[|\]$/g, '')
  const validName = isIP(host) ? expected.checkIP(host) : expected.checkHost(host)
  if (!validName || Date.now() < Date.parse(expected.validFrom) || Date.now() > Date.parse(expected.validTo)) {
    throw new Error('Pinned certificate has an invalid hostname or validity period')
  }
  await new Promise((resolve, reject) => {
    const socket = tls.connect({
      host, port:Number(url.port || 443), servername:isIP(host) ? undefined : host, rejectUnauthorized:false,
    })
    socket.setTimeout(5000, () => socket.destroy(new Error('TLS connection timed out')))
    socket.once('error', reject)
    socket.once('secureConnect', () => {
      const matched = expected.raw.equals(socket.getPeerCertificate().raw)
      socket.destroy()
      if (matched) resolve()
      else reject(new Error('Server certificate differs from the pinned certificate'))
    })
  })
  return createHash('sha256').update(expected.publicKey.export({format:'der', type:'spki'})).digest('base64')
}

async function main() {
  const args = process.argv.slice(2)
  if (args.length && (args.length !== 1 || args[0] !== '--all-controls')) throw new Error('Usage: node pc-caller.mjs [--all-controls]')
  const allControls = args[0] === '--all-controls'
  if (!process.env.PHONE_NECK_CALLER_URL) throw new Error('Set PHONE_NECK_CALLER_URL to the authorized caller link')
  const url = new URL(process.env.PHONE_NECK_CALLER_URL)
  const loopback = ['localhost', '127.0.0.1', '[::1]'].includes(url.hostname)
  if (url.protocol !== 'https:' && !(loopback && url.protocol === 'http:')) throw new Error('Use HTTPS for LAN calls')
  if (!new URLSearchParams(url.hash.slice(1)).get('token') || url.username || url.password) throw new Error('Invalid caller link')
  const flags = ['--use-fake-ui-for-media-stream', '--autoplay-policy=no-user-gesture-required']
  if (process.env.PHONE_NECK_PIN_CERT) {
    if (url.protocol !== 'https:') throw new Error('Certificate pinning requires HTTPS')
    flags.push('--ignore-certificate-errors-spki-list=' + await certificatePin(url, process.env.PHONE_NECK_PIN_CERT))
  }
  const usbLog = process.env.PHONE_NECK_TEST_USB_LOG
  const fakeAudio = process.env.PHONE_NECK_TEST_AUDIO === '1'
  if (fakeAudio) flags.push('--use-fake-device-for-media-stream')
  const browser = await launchChrome(flags)
  let page, callId, ice, muted, yawFaultSeq, ended = false
  const presses = [], commands = [], acknowledgements = new Map()
  const results = []
  let incoming = 0, outgoing = 0
  function metrics(message) {
    if (message.method !== 'Runtime.consoleAPICalled') return
    const args = message.params.args
    if (args[0]?.value !== 'phone-neck' || typeof args[1]?.value !== 'string') return
    let sample
    try { sample = JSON.parse(args[1].value) } catch { return }
    if (sample.event === 'ring') callId = sample.callId
    if (sample.event === 'end') ended = true
    if (!callId || callId !== sample.callId) return
    if (sample.event === 'inbound-rtp') incoming = sample.packetsReceived
    if (sample.event === 'outbound-rtp') outgoing = sample.packetsSent
    if (sample.event === 'ice-path') ice = {local:sample.local, remote:sample.remote}
    if (sample.event === 'control-press') presses.push(sample.direction)
    if (sample.event === 'command-send') commands.push({seq:sample.seq, type:sample.type, velocity:sample.velocity, atMs:sample.atMs})
    if (sample.event === 'ack' && !sample.late) acknowledgements.set(sample.seq, sample)
    if (sample.event === 'yaw-fault') yawFaultSeq = sample.seq
    if (sample.event === 'mute') muted = sample.muted
  }
  function alive() {
    if (yawFaultSeq !== undefined) throw new Error('Device reported a yaw fault on sequence ' + yawFaultSeq)
    if (ended) throw new Error('Call ended before verification completed')
  }
  try {
    page = await browser.tab(url.href, metrics)
    await until('caller page', () => page("!!document.querySelector('#call') && !location.hash"))
    console.log(fakeAudio ? 'Input: synthetic test microphone' : 'Input: default PC microphone')
    await page("document.querySelector('#call').click()")
    await until('ring', () => { alive(); return callId })
    console.log('Ringing. Answer locally on the CoreS3.')
    await until('local answer and active control channel', () => {
      alive()
      return page("!document.querySelector('#neck').disabled")
    }, 90000)
    await until('first inbound and outbound RTP samples', () => { alive(); return incoming > 0 && outgoing > 0 })
    async function checkDuplex() {
      const before = {incoming, outgoing}
      await until('RTP counts increasing in both directions', () => {
        alive()
        return incoming > before.incoming && outgoing > before.outgoing
      })
    }
    async function toggleMute(expected) {
      const pressed = await page("document.querySelector('#mute').click(); document.querySelector('#mute').getAttribute('aria-pressed')")
      if (pressed !== String(expected)) throw new Error('Unexpected mute button state')
      await until('microphone mute state', () => { alive(); return muted === expected })
      await checkDuplex()
    }
    await checkDuplex()
    await page.send('Page.bringToFront')
    await page.send('Emulation.setTouchEmulationEnabled', {enabled:true})

    async function observedMotion(direction, firstSeq, lastSeq) {
      const label = '[phone-call] '
      for (const line of (await readFile(usbLog, 'utf8')).split(/\r?\n/)) {
        if (!line.includes(callId) || !line.includes(label)) continue
        let event
        try { event = JSON.parse(line.slice(line.indexOf(label) + label.length)) } catch { continue }
        if (event.id !== callId || !Number.isSafeInteger(event.seq) || event.seq < firstSeq || event.seq > lastSeq) continue
        if (direction === 'left' || direction === 'right') {
          if (event.event === 'yaw-moved') return { seq:event.seq, deviceTicks:event.ticks }
        } else if (event.event === 'motion-feedback') {
          const change = event.pitchAfter - event.pitchBefore
          if (change * (direction === 'up' ? -1 : 1) >= 1)
            return { seq:event.seq, deviceTicks:event.ticks, pitchChange:change }
        }
      }
    }

    async function gesture(direction, hold = false) {
      const start = commands.length, pressCount = presses.length
      const point = await page(`(() => {
        const box = document.querySelector('[data-dir=${direction}]').getBoundingClientRect()
        return { x:box.x + box.width / 2, y:box.y + box.height / 2 }
      })()`)
      const yaw = direction === 'left' || direction === 'right'
      const pressMs = hold ? 3000 : yaw ? 2300 : 100
      const mediaAtPress = {incoming, outgoing}
      await page.send('Input.dispatchTouchEvent', {type:'touchStart', touchPoints:[point]})
      await sleep(pressMs)
      await page.send('Input.dispatchTouchEvent', {type:'touchEnd', touchPoints:[]})
      const holdRtp = hold ? {packetsReceived:incoming - mediaAtPress.incoming, packetsSent:outgoing - mediaAtPress.outgoing} : undefined
      if (hold && !(holdRtp.packetsReceived > 0 && holdRtp.packetsSent > 0)) throw new Error('RTP did not advance in both directions during the hold')
      const expectedType = hold || yaw ? 'stop' : 'step'
      const terminal = await until(direction + ' ' + expectedType + ' command', () => {
        alive()
        return commands.slice(start).find(command => command.type === expectedType)
      }, 4000).catch(error => { throw new Error(error.message + ' (commands ' + JSON.stringify(commands.slice(start)) + ', presses ' + JSON.stringify(presses.slice(pressCount)) + ')') })
      const ack = await until(direction + ' ' + expectedType + ' ACK', () => {
        alive()
        return acknowledgements.get(terminal.seq)
      }, 8000)
      if (ack.applied !== true) throw new Error('Device did not confirm the ' + direction + ' ' + expectedType)
      if (expectedType === 'step') await sleep(1000)
      await checkDuplex()
      const sent = commands.slice(start)
      if (presses.length !== pressCount + 1 || presses[pressCount] !== direction)
        throw new Error('Unexpected gesture in control telemetry')
      if (sent.at(-1) !== terminal || (!hold && !yaw && sent.length !== 1))
        throw new Error('Unexpected additional command after ' + direction + ' ' + expectedType)
      const appliedSeqs = []
      let maxSetpointGapMs
      if (hold || yaw) {
        const movements = sent.slice(0, -1)
        if (yaw) {
          const velocity = direction === 'left' ? 1 : -1
          if (movements.some(command => command.velocity !== velocity)) throw new Error('Incorrect yaw direction')
          const intervals = movements.slice(1).map((command, i) => command.atMs - movements[i].atMs)
          maxSetpointGapMs = Math.max(...intervals)
          if (!intervals.length || maxSetpointGapMs >= 300 || terminal.atMs - movements.at(-1).atMs >= 300)
            throw new Error('Setpoint stream stalled during the hold')
        }
        for (const motion of movements) {
          const response = acknowledgements.get(motion.seq)
          if (motion.type !== (yaw ? 'yaw' : 'neck') || motion.seq >= terminal.seq)
            throw new Error('Unexpected command in held movement')
          if (!yaw && !response && motion !== movements.at(-1)) throw new Error('Missing ACK for held movement ' + motion.seq)
          if (response?.applied === true) appliedSeqs.push(motion.seq)
          else if (response && !['busy','rate','superseded'].includes(response.reason))
            throw new Error('Device rejected held movement ' + motion.seq)
        }
        if (!appliedSeqs.length) throw new Error('No applied setpoint ACK for the gesture')
      } else appliedSeqs.push(terminal.seq)
      const motion = usbLog && await until(direction + ' movement in the device USB log',
        () => observedMotion(direction, sent[0].seq, terminal.seq), 2000)
      results.push({direction, gesture:hold || yaw ? 'hold' : 'tap', pressMs, appliedSeqs,
        terminalSeq:terminal.seq, terminalType:terminal.type, ackRttMs:ack.roundTripMs, maxSetpointGapMs, holdRtp,
        ...(motion && {motion})})
    }

    if (allControls) {
      await gesture('right')
      await gesture('left')
      await toggleMute(true)
      await toggleMute(false)
      await gesture('up')
      await gesture('down')
      await gesture('left', true)
      await gesture('right')
    } else await gesture('left')
    if (!commands.every((command, index) => command.seq === index + 1)) throw new Error('Duplicate or missing command sequence')
    console.log(JSON.stringify({result:'PASS', callId,
      ...(allControls ? {controls:results, muteToggleVerified:true} : {stopSeq:results[0].terminalSeq, ackRttMs:results[0].ackRttMs}),
      packetsReceived:incoming, packetsSent:outgoing, ice}))
  } finally {
    try {
      if (page && !ended) await page("document.querySelector('#end')?.click()")
      if (callId && !ended) await until('local hangup', () => ended, 1500)
    } finally { await browser.close() }
  }
}

main().catch(error => {
  console.error('FAIL', error.message)
  process.exitCode = 1
})
