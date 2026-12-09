const rad = Math.PI / 180
const step = 4 * rad
const stepMs = 200
const tapStep = 5 * rad
const tapStepMs = 250
const silenceMs = 300
const feedbackSilenceMs = 650
const yawSpeedLimit = 36 * rad
const stepDeadlineMs = 2000
const clamp = (value, low, high) => Math.max(low, Math.min(value, high))

export function createNeck({
  callId,
  motion,
  readVerticalAngularSpeed,
  now,
  elapsed,
  arm,
  cancel,
  log,
  receipt,
  ack,
  observe,
  yawFault: notifyYawFault,
  onFault,
}) {
  let lastSeq = 0
  let generation = 0
  let watchdog, renewedAt, lease, moving, releasing, servoIO, lastStep, oneShot, yaw
  let active = true
  let needsRelease = false
  let releasePending = false
  let yawPrepared = false
  function stop(reason, seq = lastSeq, keepYaw = false) {
    generation++
    const wasYawing = yaw !== undefined
    if (yaw) {
      if (yaw.timer !== undefined) cancel(yaw.timer)
      if (yaw.feedbackTimer !== undefined) cancel(yaw.feedbackTimer)
      yaw = undefined
    }
    if (oneShot) {
      if (oneShot.timer !== undefined) cancel(oneShot.timer)
      oneShot.finish?.()
      oneShot = undefined
    }
    if (watchdog !== undefined) cancel(watchdog)
    watchdog = undefined
    const held = lease
    const keep = keepYaw && yawPrepared
    if (held && (!keep || wasYawing)) {
      if (!keep) {
        lease = undefined
        yawPrepared = false
      }
      log('stop', seq, reason)
      const prior = releasePending ? releasing : servoIO
      const release = () => held.close()
      const brake = async () => {
        let stopped = false
        try {
          stopped = (await held.writeYawPWM(0)).ok
          if (!stopped) throw new Error('Yaw stop unconfirmed')
        } finally {
          if (!stopped && lease === held) {
            lease = undefined
            yawPrepared = false
            await release()
          }
        }
      }
      const finish = keep ? brake : release
      releasePending = true
      const completion = Promise.resolve(prior ? Promise.resolve(prior).then(finish, finish) : finish())
        .then((result) => {
          if (result?.ok === false) throw new Error('Torque release failed')
        })
        .finally(() => {
          if (releasing === completion) releasePending = false
        })
      releasing = completion
    }
    return releasing
  }
  function expire() {
    needsRelease = true
    stop('timeout', lastSeq, yaw !== undefined)?.catch(onFault)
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
      if (yaw) return
      if (msg.seq === lastSeq && watchdog !== undefined && !needsRelease) renew()
      return
    }
    if (msg.seq <= lastSeq) return
    const { pan, tilt, seq } = msg
    if (msg.type === 'stop' || (msg.type === 'yaw' && msg.velocity === 0)) {
      lastSeq = seq
      needsRelease = false
      try {
        const released = stop('release', seq, yaw !== undefined || !moving)
        log('receive', seq, 'stop')
        receipt?.(seq)
        await Promise.all([released, moving])
      } catch (error) {
        if (active) ack(seq, false, 'release-unconfirmed')
        throw error
      }
      if (active) ack(seq, true)
      return
    }
    if (msg.type === 'yaw') {
      if (!Number.isFinite(msg.velocity) || Math.abs(msg.velocity) > 1) return
      lastSeq = seq
      if (
        needsRelease ||
        (!yaw && (moving || (lease && !yawPrepared) || oneShot || releasePending || watchdog !== undefined))
      ) {
        ack(seq, false, needsRelease ? 'release-required' : 'busy')
        return
      }
      renew()
      const first = !yaw
      if (first) yaw = { velocity: 0, applied: 0, seq }
      const changed = yaw.velocity !== msg.velocity
      if (Math.sign(yaw.velocity) !== Math.sign(msg.velocity)) yaw.intentSeq = seq
      yaw.seq = seq
      yaw.velocity = msg.velocity
      ack(seq, true)
      if (first) {
        log('receive', seq, 'yaw')
        tickYaw(yaw)
      } else if (changed) runYaw(yaw)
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
    if (yaw || oneShot || (discrete && (watchdog !== undefined || releasePending))) {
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
    let completed
    try {
      try {
        completed = await moving
      } finally {
        if (tap && oneShot === tap) await stop('step-complete', tap.seq, true)
      }
    } catch (error) {
      if (active && completed) ack(seq, false, 'release-unconfirmed')
      throw error
    } finally {
      moving = undefined
    }
    if (active && completed) ack(seq, true)
  }
  function tickYaw(state) {
    if (yaw !== state) return
    state.timer = arm(() => tickYaw(state), 100)
    if (!moving) runYaw(state)
  }
  function runYaw(state) {
    if (moving) {
      state.changed = true
      return
    }
    state.changed = false
    moving = advanceYaw(state)
      .catch(() => yawFault(state, 'driver'))
      .finally(() => {
        moving = undefined
        if (state.changed && yaw === state) runYaw(state)
      })
  }
  function yawFault(state, reason) {
    if (yaw !== state) return
    needsRelease = true
    log('yaw-fault', state.seq, reason)
    stop(reason)?.catch(onFault)
    notifyYawFault?.(state.seq, reason)
  }
  function yawCurrent(state) {
    if (!active || yaw !== state) return false
    if (elapsed(renewedAt, now()) >= silenceMs) {
      expire()
      return false
    }
    return true
  }
  async function advanceYaw(state) {
    if (!yawCurrent(state)) return
    if (!lease) {
      const acquired = await motion.acquireTorque('yaw-pwm')
      if (!acquired.ok) {
        yawFault(state, 'torque')
        return
      }
      if (!yawCurrent(state)) {
        await acquired.value.close()
        return
      }
      lease = acquired.value
    }
    if (!lease.prepareYawPWM || !lease.writeYawPWM || !lease.readYawSpeed) {
      yawFault(state, 'unsupported')
      return
    }
    if (!yawPrepared) {
      servoIO = lease.prepareYawPWM()
      const prepared = await servoIO
      servoIO = undefined
      if (!yawCurrent(state)) return
      if (!prepared.ok) return yawFault(state, 'driver')
      yawPrepared = true
    }
    if (state.applied && Math.sign(state.velocity) !== Math.sign(state.applied)) {
      servoIO = lease.writeYawPWM(0)
      const stopped = await servoIO
      servoIO = undefined
      if (!yawCurrent(state)) return
      if (!stopped.ok) return yawFault(state, 'write')
      state.applied = 0
      if (state.feedbackTimer !== undefined) cancel(state.feedbackTimer)
      state.feedbackTimer = undefined
    }
    const feedbackStarted = now()
    servoIO = lease.readYawSpeed()
    const sample = await servoIO
    servoIO = undefined
    if (!yawCurrent(state)) return
    const age = elapsed(feedbackStarted, now())
    const speed = Math.abs(readVerticalAngularSpeed ? readVerticalAngularSpeed() * rad : sample.value)
    if (!sample.ok || !Number.isFinite(speed) || age >= silenceMs) {
      if (state.applied && state.feedbackTimer !== undefined) return
      if (!state.applied && !state.retriedStart) {
        state.retriedStart = true
        return
      }
      return yawFault(state, 'feedback')
    }
    if (state.applied && Math.sign(state.velocity) !== Math.sign(state.applied)) return
    if (state.feedbackTimer !== undefined) cancel(state.feedbackTimer)
    state.feedbackTimer = arm(() => yawFault(state, 'feedback'), feedbackSilenceMs - age)
    const time = now()
    const velocity = state.velocity
    if (state.applied) {
      state.speedDistance += ((state.lastSpeed + speed) * elapsed(state.lastSpeedAt, time)) / 2000
      state.lastSpeed = speed
      state.lastSpeedAt = time
      const window = elapsed(state.speedWindowAt, time)
      if (window >= 250) {
        if (state.speedDistance > (yawSpeedLimit * window) / 1000) return yawFault(state, 'speed')
        state.speedWindowAt = time
        state.speedDistance = 0
      }
      if (speed >= rad) {
        state.progressAt = time
        if (!state.motionSeen) {
          state.motionSeen = true
          log('yaw-moved', state.intentSeq)
        }
      } else if (Math.abs(velocity) >= 0.25 && elapsed(state.progressAt, time) >= 1000)
        return yawFault(state, 'no-progress')
    }
    if (state.applied === velocity) return
    servoIO = lease.writeYawPWM(velocity)
    const write = await servoIO
    servoIO = undefined
    if (!yawCurrent(state)) return
    if (!write.ok) {
      if (!state.applied && !state.retriedStart && write.error?.message === 'Yaw feedback expired') {
        state.retriedStart = true
        return
      }
      return yawFault(state, 'write')
    }
    if (!state.applied) {
      state.motionSeen = false
      state.progressAt = now()
      state.lastSpeed = speed
      state.lastSpeedAt = state.progressAt
      state.speedWindowAt = state.progressAt
      state.speedDistance = 0
      log('yaw-start', state.intentSeq)
    }
    state.retriedStart = false
    state.applied = velocity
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
    if (yawPrepared && (pan || !lease.setPitch || !lease.readPitch)) {
      const held = lease
      lease = undefined
      yawPrepared = false
      if ((await held.close())?.ok === false) throw new Error('Torque release failed')
      if (!isCurrent()) return
    }
    if (!lease) {
      log('torque-start', seq)
      const result = await motion.acquireTorque(pan ? undefined : 'yaw-pwm')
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
    const readPitch = pan === 0 && lease.readPitch && lease.setPitch
    const readPose = async () => {
      if (!readPitch) return lease.readRotation()
      const result = await lease.readPitch()
      return result.ok ? { ok: true, value: { p: result.value } } : result
    }
    log('feedback-start', seq)
    servoIO = readPose()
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
    if (!(p <= -4.99 * rad && p >= -85.01 * rad) || (!readPitch && !(y >= -128 * rad && y <= 128 * rad))) {
      ack(seq, false, 'pose')
      await stop('pose')
      return
    }
    const angle = tap ? tapStep : step
    const duration = tap ? tapStepMs : stepMs
    const pitch = clamp(p - tilt * angle, -85 * rad, -5 * rad)
    const target = {
      position: motion.pose.body.position,
      rotation: {
        y: readPitch ? undefined : clamp(y + pan * angle, -128 * rad, 128 * rad),
        p: pitch,
        r: 0,
      },
    }
    if (tap) {
      cancel(tap.timer)
      tap.timer = undefined
    }
    lastStep = now()
    log('accept', seq)
    servoIO = readPitch ? lease.setPitch(pitch, duration / 1000) : lease.setPose(target, duration / 1000)
    const result = await servoIO
    servoIO = undefined
    log(result.ok ? 'servo-write' : 'servo-error', seq)
    if (active && (!tap || !result.ok)) ack(seq, result.ok, result.ok ? undefined : 'write')
    if (!result.ok && version === generation) await stop('driver')
    if (result.ok && tap && oneShot === tap) {
      const remaining = readPitch ? duration - elapsed(lastStep, now()) : duration
      if (remaining > 0)
        await new Promise((resolve) => {
          tap.finish = resolve
          tap.timer = arm(() => {
            tap.timer = undefined
            tap.finish = undefined
            resolve(undefined)
          }, remaining)
        })
      if (observe && active && oneShot === tap) {
        servoIO = readPose()
        const after = await servoIO
        servoIO = undefined
        if (active && oneShot === tap) {
          if (after.ok) observe(seq, { y, p }, target.rotation, after.value)
          else log('observation-error', seq, after.error?.code)
        }
      }
      return oneShot === tap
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
