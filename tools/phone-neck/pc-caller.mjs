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
  const fakeAudio = process.env.PHONE_NECK_TEST_AUDIO === '1'
  if (fakeAudio) flags.push('--use-fake-device-for-media-stream')
  const browser = await launchChrome(flags)
  let page, callId, stepSeq, stepAck, ice, ended = false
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
    if (sample.event === 'command-send' && sample.type === 'step') stepSeq = sample.seq
    if (sample.event === 'ack' && stepSeq !== undefined && sample.seq === stepSeq) stepAck = sample
  }
  function alive() {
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
    const before = {incoming, outgoing}
    await until('RTP packet counts increasing in both directions', () => {
      alive()
      return incoming > before.incoming && outgoing > before.outgoing
    })
    await page.send('Page.bringToFront')
    await page.send('Emulation.setTouchEmulationEnabled', {enabled:true})
    const point = await page(`(() => {
      const box = document.querySelector('[data-dir=left]').getBoundingClientRect()
      return { x:box.x + box.width / 2, y:box.y + box.height / 2 }
    })()`)
    await page.send('Input.dispatchTouchEvent', {type:'touchStart', touchPoints:[point]})
    await sleep(100)
    await page.send('Input.dispatchTouchEvent', {type:'touchEnd', touchPoints:[]})
    await until('on-time applied ACK for the left step', () => {
      alive()
      if (stepAck && (!stepAck.applied || stepAck.late)) throw new Error('Device did not confirm the left step in time')
      return stepAck?.applied === true && stepAck.late !== true
    }, 8000)
    console.log(JSON.stringify({result:'PASS', callId, stepSeq, ackRttMs:stepAck.roundTripMs,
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
