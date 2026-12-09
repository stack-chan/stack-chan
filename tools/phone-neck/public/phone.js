const element = (id) => document.getElementById(id)
const callButton = element('call')
const muteButton = element('mute')
const endButton = element('end')
const neck = element('neck')
const remote = element('remote')
const cameraToggle = element('camera-toggle')
const cameraStatus = element('camera-status')
const cameraImage = element('camera-image')
const token = new URLSearchParams(location.hash.slice(1)).get('token')
history.replaceState(null, '', location.pathname + location.search)

let active
const report = (event, fields = {}) => {
  const atMs = performance.now()
  const {callId, message, ...values} = fields
  const sample = { event, atMs, epochMs: performance.timeOrigin + atMs, ...values }
  console.info('phone-neck', JSON.stringify({ ...sample, callId, message }))
  if (active && (!callId || callId === active.id)) {
    if (active.samples.length === 64) active.samples.shift()
    active.samples.push(sample)
  }
}
function status(message) { element('status').textContent = message }

function cameraState(s, state, message = '') {
  clearTimeout(s.cameraTimer)
  s.cameraState = state
  cameraToggle.setAttribute('aria-pressed', String(state === 'on'))
  cameraToggle.disabled = state === 'pending' || s.ending || s.dc?.readyState !== 'open'
  cameraStatus.textContent = message
  cameraStatus.hidden = !message
  if (state !== 'on') {
    s.cameraFrame = undefined
    cameraImage.getContext('2d')?.clearRect(0, 0, cameraImage.width, cameraImage.height)
    cameraImage.hidden = true
  }
}

function receiveCameraChunk(s, message) {
  const headerBytes = 12
  const imageBytes = cameraImage.width * cameraImage.height * 2
  if (s.cameraState !== 'on' || !(message instanceof ArrayBuffer) ||
      message.byteLength <= headerBytes || message.byteLength > headerBytes + 768) return
  const header = new DataView(message)
  const id = header.getUint32(0)
  const offset = header.getUint32(4)
  const total = header.getUint32(8)
  const bytes = new Uint8Array(message, headerBytes)
  if (!id || total !== imageBytes || offset + bytes.length > total) return

  if (offset === 0) s.cameraFrame = { id, received: 0, bytes: new Uint8Array(total) }
  const frame = s.cameraFrame
  if (!frame || frame.id !== id || frame.received !== offset) {
    s.cameraFrame = undefined
    return
  }
  frame.bytes.set(bytes, offset)
  frame.received += bytes.length
  if (frame.received !== total) return
  s.cameraFrame = undefined

  const context = cameraImage.getContext('2d')
  if (!context) return
  const image = context.createImageData(cameraImage.width, cameraImage.height)
  const pixels = new DataView(frame.bytes.buffer)
  for (let i = 0, j = 0; i < total; i += 2, j += 4) {
    const color = pixels.getUint16(i, true)
    image.data[j] = (color >>> 11) * 255 / 31
    image.data[j + 1] = ((color >>> 5) & 63) * 255 / 63
    image.data[j + 2] = (color & 31) * 255 / 31
    image.data[j + 3] = 255
  }
  context.putImageData(image, 0, 0)
  cameraImage.hidden = false
  cameraStatus.hidden = true
  console.info('phone-neck', JSON.stringify({event:'camera-frame', callId:s.id, id, bytes:total, atMs:performance.now()}))
}

async function api(path, method = 'GET', body, keepalive = false) {
  const response = await fetch('/api/' + path, {
    method, cache: 'no-store', keepalive,
    headers: { Authorization: 'Bearer ' + token, ...(body && {'Content-Type': 'application/json'}) },
    body: body && JSON.stringify(body),
    signal: keepalive ? undefined : AbortSignal.timeout(6500)
  })
  if (!response.ok) throw new Error('HTTP ' + response.status)
  return response.status === 204 ? null : response.json()
}

function flushMetrics(s, final = false) {
  if (!s.id || !s.samples.length || (s.metricsBusy && !final)) return
  s.metricsBusy = true
  const samples = s.samples.splice(0, 32)
  void api('call/' + s.id + '/metrics', 'POST', {samples}, final)
    .catch(() => {})
    .finally(() => { s.metricsBusy = false })
}

const motionDeadlines = {
  yaw: { receipt:1200, completion:1200 },
  neck: { receipt:1000, completion:3000 },
  step: { receipt:4000, completion:6000 },
  stop: { receipt:4000, completion:4000 },
}

function command(s, type, axes = {}) {
  if (s.dc?.readyState !== 'open') return
  if (type === 'stop' && s.pending.get(s.seq)?.type === 'stop') return
  if (type === 'yaw') {
    if (s.motionDisabled || s.held == null) return
    if (s.dc.bufferedAmount > s.pingMessage.length) {
      s.queueBlocked = true
      s.blockedSince ??= performance.now()
      if (performance.now() - s.blockedSince >= 300) disableMotion(s, '首の操作回線が混み合っています。')
      return
    }
    s.blockedSince = undefined
    if (s.pending.size >= 12) {
      disableMotion(s, '首の速度指令への応答が途絶えました。')
      return
    }
    s.sentDuringPress = true
  }
  if (type === 'neck' || type === 'step') {
    if (s.motionDisabled || s.held == null) return
    if (s.pending.size) {
      const pending = s.pending.get(s.seq)
      if (type === 'neck' && pending?.type === 'neck' && pending.received && s.dc.bufferedAmount === 0 && performance.now() - pending.sent < 1000) {
        try {
          s.dc.send(JSON.stringify({ type: 'hold', callId: s.id, seq: s.seq }))
        } catch { disableMotion(s, '首の操作回線が切断されました。', false) }
      }
      return
    }
    if (s.dc.bufferedAmount > s.pingMessage.length) {
      if (!s.queueBlocked) report('control-blocked', { callId:s.id, bufferedBytes:s.dc.bufferedAmount })
      s.queueBlocked = true
      return
    }
    s.sentDuringPress = true
  }
  const seq = ++s.seq
  const sent = performance.now()
  s.pending.set(seq, { sent, type, received:false })
  try {
    s.dc.send(JSON.stringify({type, callId:s.id, seq, ...axes}))
    report('command-send', {callId:s.id, seq, type, velocity:axes.velocity})
  } catch { disableMotion(s, '首の操作回線が切断されました。', false) }
}

function release(s, completed = false) {
  if (s?.held == null) return
  clearTimeout(s.holdTimer)
  clearInterval(s.repeat)
  if (s.holding && s.sentDuringPress) command(s, 'stop')
  else if (!s.holding && completed) command(s, 'step', s.axes)
  s.held = null
  if (s.queueBlocked && !s.sentDuringPress && !s.ending) {
    const error = element('motion-error')
    error.textContent = '操作回線が混み合い、首指令を送れませんでした。もう一度押してください。'
    error.hidden = false
  }
}

function cancelControl(s) {
  if (!s) return
  release(s)
  if (s.pending.get(s.seq)?.type === 'step') command(s, 'stop')
}

function discardGesture(s) {
  clearTimeout(s.holdTimer)
  clearInterval(s.repeat)
  s.held = null
}

function disableMotion(s, message, sendStop = true) {
  if (active !== s || s.ending || s.motionDisabled) return
  s.motionDisabled = true
  neck.disabled = true
  discardGesture(s)
  if (sendStop) command(s, 'stop')
  s.expired = s.pending
  s.pending = new Map()
  const error = element('motion-error')
  error.textContent = message
  element('retry-motion').hidden = s.dc?.readyState !== 'open'
  error.hidden = false
}

function finishRetry(s, success) {
  clearTimeout(s.retryTimer)
  s.pending.delete(s.retrySeq)
  s.retrySeq = undefined
  s.motionDisabled = !success
  const button = element('retry-motion')
  button.hidden = success || s.dc?.readyState !== 'open'
  button.disabled = false
  element('motion-error').textContent = success
    ? '停止を確認しました。動かしたい方向を押してください。'
    : '本体の停止を確認できませんでした。通信が戻ったら再試行してください。'
  update(s)
}

element('retry-motion').onclick = () => {
  const s = active
  if (!s?.motionDisabled || s.retrySeq || s.dc?.readyState !== 'open') return
  s.retrySeq = s.seq + 1
  element('retry-motion').disabled = true
  element('motion-error').textContent = '本体の停止を確認しています。'
  command(s, 'stop')
  s.retryTimer = setTimeout(() => finishRetry(s, false), motionDeadlines.stop.completion)
}

const driverErrors = new Map([
  ['limit', '首の可動範囲の端に近づきました。停止を確認してから逆方向に操作してください。'],
  ['speed', '首の回転が設定速度を超えました。'],
  ['no-progress', '首の回転を確認できませんでした。'],
  ['feedback', '首の角度を読み取れませんでした。'],
  ['write', 'サーボが指令を実行したか確認できませんでした。'],
  ['pose', '本体が安全な首の姿勢を確認できませんでした。'],
  ['torque', '首のサーボを有効にできませんでした。'],
])

function stopAfterFeedbackError(s) {
  discardGesture(s)
  neck.disabled = true
  command(s, 'stop')
  if (s.pending.get(s.seq)?.type !== 'stop') {
    disableMotion(s, '本体での停止を確認できませんでした。', false)
    return
  }
  s.recoveryStop = s.seq
  const error = element('motion-error')
  error.textContent = 'サーボから位置を読み取れませんでした。本体の停止を確認しています。'
  error.hidden = false
}

function finish(s, message) {
  if (active !== s) return
  if (s.ending) return
  s.ending = true
  cameraState(s, 'off')
  cancelControl(s)
  report('end', { callId:s.id, message })
  flushMetrics(s, true)
  clearTimeout(s.retryTimer)
  element('retry-motion').hidden = true
  element('retry-motion').disabled = false
  active = null
  clearInterval(s.metricsTimer)
  clearTimeout(s.openTimer)
  clearInterval(s.pingTimer)
  if (s.dc?.readyState === 'open') {
    try { s.dc.send(JSON.stringify({ type: 'end', callId: s.id })) } catch {}
  }
  clearInterval(s.watch)
  clearInterval(s.stats)
  s.stream?.getTracks().forEach(track => track.stop())
  s.pc?.close()
  remote.srcObject = null
  remote.controls = false
  neck.disabled = muteButton.disabled = endButton.disabled = true
  muteButton.setAttribute('aria-pressed', 'false')
  callButton.disabled = false
  element('motion-error').hidden = true
  status(message)
  if (s.id) api('call/' + s.id + '/end', 'POST', undefined, true).catch(() => {})
}

async function sample(s) {
  const stats = await s.pc.getStats()
  if (active !== s) return
  const selected = new Set([...stats.values()].filter(row => row.type === 'transport').map(row => row.selectedCandidatePairId))
  for (const row of stats.values()) {
    if (row.type === 'candidate-pair' && (row.selected || selected.has(row.id))) {
      report('ice-path', {callId:s.id, local:stats.get(row.localCandidateId)?.candidateType, remote:stats.get(row.remoteCandidateId)?.candidateType, rttSeconds:row.currentRoundTripTime})
    } else if ((row.type === 'inbound-rtp' || row.type === 'outbound-rtp') && (row.kind || row.mediaType) === 'audio') {
      report(row.type, {callId:s.id, packetsSent:row.packetsSent, packetsReceived:row.packetsReceived, packetsLost:row.packetsLost, jitterSeconds:row.jitter, concealedSamples:row.concealedSamples, concealmentEvents:row.concealmentEvents})
      if (row.type === 'inbound-rtp' && row.packetsReceived > 0) s.receiving = true
      if (row.type === 'outbound-rtp' && row.packetsSent > 0) s.sending = true
    }
  }
  if (s.sending && s.receiving && !s.mediaReported) {
    s.mediaReported = true
    report('first-observed-duplex-rtp', {callId:s.id, elapsedMs:performance.now()-s.start})
  }
}

function update(s) {
  if (active !== s) return
  const connected = s.pc?.connectionState === 'connected'
  cameraToggle.disabled = s.cameraState === 'pending' || !connected || s.dc?.readyState !== 'open'
  neck.disabled = s.motionDisabled || Boolean(s.recoveryStop) || !connected || s.dc?.readyState !== 'open'
  if (connected) status(remote.controls && remote.paused ? '音声を再生してください' : '通話中')
}

function wireChannel(s, dc) {
  if (dc.label !== 'oai-events' || s.dc || active !== s) { dc.close(); return }
  s.dc = dc
  dc.binaryType = 'arraybuffer'
  s.pingMessage = JSON.stringify({ type:'ping', callId:s.id })
  function ping() {
    if (active !== s) return
    try {
      dc.send(s.pingMessage)
    } catch {
      disableMotion(s, '首の操作回線が切断されました。', false)
    }
  }
  function opened() {
    if (active !== s || s.pingTimer !== undefined) return
    s.lastPong = performance.now()
    clearTimeout(s.openTimer)
    report('channel-open', { callId: s.id })
    s.pingTimer = setInterval(ping, 3000)
    update(s)
    ping()
  }
  dc.onopen = opened
  dc.onclose = () => {
    clearInterval(s.pingTimer)
    if (active === s) cameraState(s, 'off')
    element('retry-motion').hidden = true
    disableMotion(s, '首の操作回線が切断されました。', false)
  }
  dc.onmessage = ({data}) => {
    if (active !== s) return
    if (typeof data !== 'string') {
      receiveCameraChunk(s, data)
      return
    }
    let ack
    try { ack = JSON.parse(data) } catch { return }
    if (ack?.callId !== s.id) return
    if (ack.type === 'camera-status') {
      if (ack.state === 'on' && s.cameraState === 'pending') cameraState(s, 'on', '画像を取得しています')
      else if (ack.state === 'off') cameraState(s, 'off')
      else if (ack.state === 'unavailable') cameraState(s, 'off', '本体のカメラを使えませんでした')
      return
    }
    if (ack.type === 'yaw-fault') {
      if (!Number.isSafeInteger(ack.seq) || ack.seq <= 0 || ack.seq > s.seq || s.motionDisabled) return
      report('yaw-fault', {callId:s.id, seq:ack.seq, reason:ack.reason})
      disableMotion(s, '本体が首の左右操作を停止しました。' + (driverErrors.get(ack.reason) ?? 'サーボの動作を確認できませんでした。'))
      return
    }
    if (ack.type === 'pong') {
      report('pong', { callId: s.id })
      s.lastPong = performance.now()
      return
    }
    const late = s.expired?.has(ack.seq) ?? false
    const pending = late ? s.expired.get(ack.seq) : s.pending.get(ack.seq)
    if (!pending) return
    if (ack.type === 'receipt') {
      if (pending.received) return
      pending.received = true
      report('receipt', {
        callId:s.id, seq:ack.seq, late, deviceTicks:ack.deviceTicks,
        roundTripMs:performance.now()-pending.sent
      })
      return
    }
    if (ack.type !== 'ack' || typeof ack.applied !== 'boolean') return
    report('ack', {
      callId:s.id, seq:ack.seq, late, applied:ack.applied, reason:ack.reason, deviceTicks:ack.deviceTicks,
      roundTripMs:performance.now()-pending.sent
    })
    if (late) { s.expired.delete(ack.seq); return }
    s.pending.delete(ack.seq)
    if (s.retrySeq === ack.seq && pending.type === 'stop') {
      s.recoveryStop = undefined
      finishRetry(s, ack.applied)
      return
    }
    if (pending.type === 'stop') {
      if (!ack.applied) {
        disableMotion(s, '本体での停止を確認できませんでした。', false)
        return
      }
      for (const seq of s.pending.keys()) {
        if (seq < ack.seq) s.pending.delete(seq)
      }
      if (s.recoveryStop === ack.seq) {
        s.recoveryStop = undefined
        update(s)
        element('motion-error').textContent = '位置の読み取りに失敗しました。本体の停止を確認しました。もう一度押してください。'
      }
    } else if (!ack.applied) {
      if (ack.reason === 'feedback') stopAfterFeedbackError(s)
      else if (ack.reason === 'superseded' && s.pending.get(s.seq)?.type === 'stop') return
      else if (!['busy', 'rate'].includes(ack.reason)) {
        disableMotion(s, driverErrors.get(ack.reason) ?? '本体が首指令を完了できませんでした。')
      }
    }
  }
  if (dc.readyState === 'open') opened()
}

async function answer(s, offer) {
  const config = await api('ice')
  if (active !== s) return
  const pc = s.pc = new RTCPeerConnection(config)
  pc.ontrack = ({track}) => {
    if (active !== s) return
    remote.srcObject = new MediaStream([track])
    remote.play().catch(() => { if (active === s) { remote.controls = true; status('音声を再生してください') } })
  }
  pc.ondatachannel = ({channel}) => wireChannel(s, channel)
  pc.onconnectionstatechange = () => {
    if (['failed','disconnected','closed'].includes(pc.connectionState)) finish(s, '通信が切断されました')
    else update(s)
  }
  await pc.setRemoteDescription({type:'offer', sdp:offer})
  const audio = pc.getTransceivers().find(t => t.receiver.track.kind === 'audio')
  if (!audio) throw new Error('本体から音声の提案が届きませんでした')
  await audio.sender.replaceTrack(s.stream.getAudioTracks()[0])
  audio.direction = 'sendrecv'
  await pc.setLocalDescription(await pc.createAnswer())
  const deadline = performance.now() + 15000
  while (active === s && pc.iceGatheringState !== 'complete') {
    if (performance.now() > deadline) throw new Error('ICE候補の収集がタイムアウトしました')
    await delay(80)
  }
  if (active !== s) return
  await api('call/' + s.id + '/answer', 'POST', {sdp:pc.localDescription.sdp})
  if (active !== s) return
  if (s.dc?.readyState !== 'open') {
    s.openTimer = setTimeout(() => {
      report('channel-timeout', { callId: s.id })
      disableMotion(s, '本体との操作回線を開けませんでした。', false)
    }, 15000)
  }
  s.stats = setInterval(() => sample(s).catch(() => {}), 1000)
}
const delay = ms => new Promise(resolve => setTimeout(resolve, ms))
async function start() {
  if (active) return
  const s = active = {start:performance.now(), seq:0, pending:new Map(), samples:[]}
  callButton.disabled = true
  element('motion-error').hidden = true
  endButton.disabled = false
  report('call-start', { browserRevision: 2026120905 })
  status('マイクを準備しています')
  try {
    const stream = await navigator.mediaDevices.getUserMedia({audio:{echoCancellation:true}, video:false})
    if (active !== s) { stream.getTracks().forEach(t => t.stop()); return }
    s.stream = stream
    muteButton.disabled = false
    const {id} = await api('call', 'POST')
    s.id = id
    if (active !== s) { await api('call/' + id + '/end', 'POST'); return }
    report('ring', {callId:id})
    s.metricsTimer = setInterval(() => flushMetrics(s), 1000)
    status('本体の応答を待っています')
    s.watch = setInterval(() => {
      const now = performance.now()
      if (!s.motionDisabled && s.lastPong !== undefined && now - s.lastPong >= 10000) {
        report('pong-timeout', { callId: s.id })
        disableMotion(s, '本体から10秒間応答がありませんでした。')
      } else if (!s.motionDisabled) {
        for (const [seq, pending] of s.pending) {
          if (seq < s.seq && s.pending.get(s.seq)?.type === 'stop') continue
          const limits = motionDeadlines[pending.type]
          const deadline = pending.received ? limits.completion : limits.receipt
          if (now - pending.sent <= deadline) continue
          report('motion-timeout', { callId: s.id, seq })
          disableMotion(s, '本体が首指令を受理したか確認できないため、首操作を停止しました。')
          break
        }
      }
    }, 100)
    while (active === s) {
      const state = await api('call')
      if (active !== s) return
      if (state.id !== id || state.state === 'idle') { finish(s, '通話が終了しました'); return }
      if (state.offer && !s.answering) {
        s.answering = true
        status('接続中')
        answer(s, state.offer).catch(error => finish(s, error.message))
      }
      await delay(700)
    }
  } catch (error) { finish(s, '接続できませんでした（' + error.message + '）') }
}

callButton.onclick = start
endButton.onclick = () => finish(active, '通話を終了しました')
cameraToggle.onclick = () => {
  const s = active
  if (!s || cameraToggle.disabled) return
  const enabled = s.cameraState !== 'on'
  const send = enabled => s.dc.send(JSON.stringify({ type: 'camera', callId: s.id, enabled }))
  try {
    send(enabled)
    cameraState(s, 'pending', enabled ? '本体のカメラを準備しています' : '')
    s.cameraTimer = setTimeout(() => {
      if (active !== s) return
      try { send(false) } catch {}
      cameraState(s, 'off', '本体からカメラの応答がありませんでした')
    }, 7000)
  } catch {
    cameraState(s, 'off', '本体のカメラに接続できませんでした')
  }
}
muteButton.onclick = () => {
  const track = active.stream.getAudioTracks()[0]
  track.enabled = !track.enabled
  report('mute', { callId:active.id, muted:!track.enabled })
  muteButton.setAttribute('aria-pressed', String(!track.enabled))
}

const directions = {left:{pan:1,tilt:0},right:{pan:-1,tilt:0},up:{pan:0,tilt:1},down:{pan:0,tilt:-1}}
for (const button of neck.querySelectorAll('button')) {
  const press = (owner, inputAtMs) => {
    const s = active
    if (!s || neck.disabled || s.held != null || s.pending.size) return
    report('control-press', { callId:s.id, direction:button.dataset.dir, inputAtMs,
      bufferedBytes:s.dc.bufferedAmount, channelState:s.dc.readyState })
    s.sentDuringPress = false
    s.queueBlocked = false
    s.blockedSince = undefined
    element('motion-error').hidden = true
    s.held = owner
    s.axes = directions[button.dataset.dir]
    s.holding = Boolean(s.axes.pan)
    if (s.holding) {
      let previous = performance.now()
      const send = () => {
        const now = performance.now()
        if (now - previous >= 300) {
          disableMotion(s, '首の速度指令の送信が途絶えました。')
          return
        }
        previous = now
        command(s, 'yaw', {velocity:s.axes.pan})
      }
      send()
      s.repeat = setInterval(send, 100)
      return
    }
    s.holdTimer = setTimeout(() => {
      if (active !== s || s.held !== owner) return
      s.holding = true
      const send = () => command(s, 'neck', s.axes)
      send()
      s.repeat = setInterval(send, 100)
    }, 250)
  }
  button.onpointerdown = event => {
    if (event.button !== 0) return
    button.setPointerCapture(event.pointerId)
    press(event.pointerId, event.timeStamp)
  }
  button.onpointerup = event => { if (active?.held === event.pointerId) release(active, true) }
  button.onpointercancel = button.onlostpointercapture = event => {
    if (active?.held === event.pointerId) release(active)
  }
  button.onkeydown = event => {
    if ([' ', 'Enter'].includes(event.key)) {
      event.preventDefault()
      if (!event.repeat) press(button, event.timeStamp)
    }
  }
  button.onkeyup = event => {
    if ([' ', 'Enter'].includes(event.key) && active?.held === button) release(active, true)
  }
  button.onblur = () => { if (active?.held === button) release(active) }
}
window.addEventListener('blur', () => cancelControl(active))
window.addEventListener('pagehide', () => { if (active) finish(active, '通話を終了しました') })
document.addEventListener('visibilitychange', () => { if (document.hidden) cancelControl(active) })
if (!token || !navigator.mediaDevices?.getUserMedia || !window.RTCPeerConnection) {
  callButton.disabled = true
  status(token ? 'マイクを使用できるHTTPS接続が必要です' : '登録済みの通話リンクを開いてください')
}
