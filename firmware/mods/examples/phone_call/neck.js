const rad = Math.PI / 180
const step = 2 * rad
const stepMs = 100
const silenceMs = 300
const clamp = (value, low, high) => Math.max(low, Math.min(value, high))

export function createNeck({ callId, motion, now, elapsed, arm, cancel, log, receipt, ack, onFault }) {
  let lastSeq = 0
  let generation = 0
  let watchdog, renewedAt, lease, moving, releasing, servoIO, lastStep
  let active = true
  let needsRelease = false
  function stop(reason) {
    generation++
    if (watchdog !== undefined) cancel(watchdog)
    watchdog = undefined
    const held = lease
    lease = undefined
    if (held) {
      log('stop', lastSeq, reason)
      const release = () => held.close()
      const closed = servoIO ? Promise.resolve(servoIO).then(release, release) : release()
      releasing = Promise.resolve(closed).then((result) => {
        if (result?.ok === false) throw new Error('Torque release failed')
      })
    }
    return releasing
  }
  function expire() {
    needsRelease = true
    stop('timeout')?.catch(onFault)
  }
  function renew() {
    if (watchdog !== undefined) cancel(watchdog)
    renewedAt = now()
    watchdog = arm(expire, silenceMs)
  }
  async function receive(msg) {
    if (!active || msg?.callId !== callId || !Number.isSafeInteger(msg.seq)) return
    if (watchdog !== undefined && elapsed(renewedAt, now()) >= silenceMs) expire()
    if (msg.type === 'hold') {
      if (msg.seq === lastSeq && watchdog !== undefined && !needsRelease) renew()
      return
    }
    if (msg.seq <= lastSeq) return
    const { pan, tilt, seq } = msg
    if (msg.type === 'stop') {
      lastSeq = seq
      needsRelease = false
      const released = stop('release')
      log('receive', seq, 'stop')
      receipt?.(seq)
      await Promise.all([released, moving])
      if (active) ack(seq, true)
      return
    }
    if (
      msg.type !== 'neck' ||
      ![-1, 0, 1].includes(pan) ||
      ![-1, 0, 1].includes(tilt) ||
      Math.abs(pan) + Math.abs(tilt) !== 1
    )
      return
    lastSeq = seq
    log('receive', seq, 'neck')
    receipt?.(seq)
    if (needsRelease) {
      ack(seq, false, 'release-required')
      return
    }
    renew()
    if (moving || (lastStep !== undefined && elapsed(lastStep, now()) < stepMs)) {
      ack(seq, false, moving ? 'busy' : 'rate')
      return
    }
    moving = apply(seq, pan, tilt, generation)
    try {
      await moving
    } finally {
      moving = undefined
    }
  }
  async function apply(seq, pan, tilt, version) {
    await releasing
    if (version !== generation || seq !== lastSeq) {
      if (active) ack(seq, false, 'superseded')
      return
    }
    if (!lease) {
      log('torque-start', seq)
      const result = await motion.acquireTorque()
      if (!result.ok) {
        log('torque-error', seq, result.error?.code)
        if (active) ack(seq, false, 'torque')
        return
      }
      if (version !== generation) {
        await result.value.close()
        if (active) ack(seq, false, 'superseded')
        return
      }
      lease = result.value
    }
    if (seq !== lastSeq) {
      ack(seq, false, 'superseded')
      return
    }
    log('feedback-start', seq)
    servoIO = lease.readRotation()
    const sample = await servoIO
    servoIO = undefined
    if (version !== generation || lastSeq !== seq) {
      if (active) ack(seq, false, 'superseded')
      return
    }
    if (!sample.ok) {
      log('feedback-error', seq, sample.error?.code)
      ack(seq, false, 'feedback')
      await stop('feedback')
      return
    }
    const { y, p } = sample.value
    if (!(y >= -128 * rad && y <= 128 * rad && p <= -4.99 * rad && p >= -85.01 * rad)) {
      ack(seq, false, 'pose')
      await stop('pose')
      return
    }
    const target = {
      position: motion.pose.body.position,
      rotation: {
        y: clamp(y + pan * step, -128 * rad, 128 * rad),
        p: clamp(p - tilt * step, -85 * rad, -5 * rad),
        r: 0,
      },
    }
    lastStep = now()
    log('accept', seq)
    servoIO = lease.setPose(target, stepMs / 1000)
    const result = await servoIO
    servoIO = undefined
    log(result.ok ? 'servo-write' : 'servo-error', seq)
    if (active) ack(seq, result.ok, result.ok ? undefined : 'write')
    if (!result.ok && version === generation) await stop('driver')
  }
  return {
    receive,
    close() {
      active = false
      return Promise.all([stop('closed'), moving])
    },
  }
}
