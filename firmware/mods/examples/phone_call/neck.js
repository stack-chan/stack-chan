const rad = Math.PI / 180
const step = 4 * rad
const stepMs = 200
const tapStep = 5 * rad
const tapStepMs = 250
const silenceMs = 300
const stepDeadlineMs = 2000
const clamp = (value, low, high) => Math.max(low, Math.min(value, high))

export function createNeck({ callId, motion, now, elapsed, arm, cancel, log, receipt, ack, observe, onFault }) {
  let lastSeq = 0
  let generation = 0
  let watchdog, renewedAt, lease, moving, releasing, servoIO, lastStep, oneShot
  let active = true
  let needsRelease = false
  let releasePending = false
  function stop(reason, seq = lastSeq) {
    generation++
    if (oneShot) {
      if (oneShot.timer !== undefined) cancel(oneShot.timer)
      oneShot.finish?.()
      oneShot = undefined
    }
    if (watchdog !== undefined) cancel(watchdog)
    watchdog = undefined
    const held = lease
    lease = undefined
    if (held) {
      log('stop', seq, reason)
      const release = () => held.close()
      const closed = servoIO ? Promise.resolve(servoIO).then(release, release) : release()
      releasePending = true
      releasing = Promise.resolve(closed)
        .then((result) => {
          if (result?.ok === false) throw new Error('Torque release failed')
        })
        .finally(() => {
          releasePending = false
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
  function expireStep(tap) {
    if (oneShot !== tap) return
    tap.expired = true
    stop('step-timeout', tap.seq)?.catch(onFault)
    if (active) ack(tap.seq, false, 'deadline')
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
    const discrete = msg.type === 'step'
    if (
      (!discrete && msg.type !== 'neck') ||
      ![-1, 0, 1].includes(pan) ||
      ![-1, 0, 1].includes(tilt) ||
      Math.abs(pan) + Math.abs(tilt) !== 1
    )
      return
    lastSeq = seq
    log('receive', seq, msg.type)
    receipt?.(seq)
    if (needsRelease) {
      ack(seq, false, 'release-required')
      return
    }
    if (oneShot || (discrete && (watchdog !== undefined || releasePending))) {
      ack(seq, false, 'busy')
      return
    }
    if (!discrete) renew()
    if (moving || (lastStep !== undefined && elapsed(lastStep, now()) < stepMs)) {
      ack(seq, false, moving ? 'busy' : 'rate')
      return
    }
    const tap = discrete ? { seq, started: now(), expired: false } : undefined
    if (tap) {
      oneShot = tap
      tap.timer = arm(() => {
        tap.timer = undefined
        expireStep(tap)
      }, stepDeadlineMs)
    }
    moving = apply(seq, pan, tilt, generation, tap)
    try {
      await moving
    } finally {
      try {
        if (tap && oneShot === tap) await stop('step-complete', tap.seq)
      } finally {
        moving = undefined
      }
    }
  }
  async function apply(seq, pan, tilt, version, tap) {
    function isCurrent() {
      if (tap && oneShot === tap && elapsed(tap.started, now()) >= stepDeadlineMs) expireStep(tap)
      if (version === generation && (tap || seq === lastSeq)) return true
      if (active && !tap?.expired) ack(seq, false, 'superseded')
      return false
    }
    if (releasePending) await releasing
    if (!isCurrent()) return
    if (!lease) {
      log('torque-start', seq)
      const result = await motion.acquireTorque()
      if (!result.ok) {
        log('torque-error', seq, result.error?.code)
        if (active && !tap?.expired) ack(seq, false, 'torque')
        return
      }
      if (!isCurrent()) {
        await result.value.close()
        return
      }
      lease = result.value
    }
    log('feedback-start', seq)
    servoIO = lease.readRotation()
    const sample = await servoIO
    servoIO = undefined
    if (!isCurrent()) return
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
    const angle = tap ? tapStep : step
    const duration = tap ? tapStepMs : stepMs
    const target = {
      position: motion.pose.body.position,
      rotation: {
        y: clamp(y + pan * angle, -128 * rad, 128 * rad),
        p: clamp(p - tilt * angle, -85 * rad, -5 * rad),
        r: 0,
      },
    }
    if (tap) {
      cancel(tap.timer)
      tap.timer = undefined
    }
    lastStep = now()
    log('accept', seq)
    servoIO = lease.setPose(target, duration / 1000)
    const result = await servoIO
    servoIO = undefined
    log(result.ok ? 'servo-write' : 'servo-error', seq)
    if (active) ack(seq, result.ok, result.ok ? undefined : 'write')
    if (!result.ok && version === generation) await stop('driver')
    if (result.ok && tap && oneShot === tap) {
      await new Promise((resolve) => {
        tap.finish = resolve
        tap.timer = arm(() => {
          tap.timer = undefined
          tap.finish = undefined
          resolve(undefined)
        }, duration)
      })
      if (observe && active && oneShot === tap) {
        servoIO = lease.readRotation()
        const after = await servoIO
        servoIO = undefined
        if (active && oneShot === tap) {
          if (after.ok) observe(seq, { y, p }, target.rotation, after.value)
          else log('observation-error', seq, after.error?.code)
        }
      }
    }
  }
  return {
    receive,
    close() {
      active = false
      return Promise.all([stop('closed'), moving])
    },
  }
}
