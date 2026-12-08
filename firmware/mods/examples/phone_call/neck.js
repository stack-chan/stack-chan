const rad = Math.PI / 180
const step = 2 * rad
const stepMs = 100
const clamp = (value, low, high) => Math.max(low, Math.min(value, high))

export function createNeck({ callId, motion, now, elapsed, arm, cancel, log, ack, onFault }) {
  let lastSeq = 0
  let generation = 0
  let watchdog, lease, moving, releasing, lastStep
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
      releasing = Promise.resolve(held.close()).then((result) => {
        if (result?.ok === false) throw new Error('Torque release failed')
      })
    }
    return releasing
  }
  async function receive(msg) {
    if (!active || msg?.callId !== callId || !Number.isSafeInteger(msg.seq) || msg.seq <= lastSeq) return
    const { pan, tilt, seq } = msg
    if (msg.type === 'stop') {
      lastSeq = seq
      needsRelease = false
      const released = stop('release')
      ack(seq, true)
      await released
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
    if (watchdog !== undefined) cancel(watchdog)
    if (needsRelease) {
      ack(seq, false)
      return
    }
    watchdog = arm(() => {
      needsRelease = true
      stop('timeout')?.catch(onFault)
    }, 300)
    if (moving || (lastStep !== undefined && elapsed(lastStep, now()) < stepMs)) {
      ack(seq, false)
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
    if (!lease) {
      const result = await motion.acquireTorque()
      if (!result.ok) {
        if (active) ack(seq, false)
        return
      }
      if (version !== generation) {
        await result.value.close()
        if (active) ack(seq, false)
        return
      }
      lease = result.value
    }
    if (seq !== lastSeq) {
      ack(seq, false)
      return
    }
    const sample = await lease.readRotation()
    if (version !== generation || lastSeq !== seq) {
      if (active) ack(seq, false)
      return
    }
    if (!sample.ok) {
      ack(seq, false)
      await stop('feedback')
      return
    }
    const { y, p } = sample.value
    if (!(y >= -128 * rad && y <= 128 * rad && p <= -4.99 * rad && p >= -85.01 * rad)) {
      ack(seq, false)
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
    ack(seq, true)
    const result = await lease.setPose(target, stepMs / 1000)
    log(result.ok ? 'servo-write' : 'servo-error', seq)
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
