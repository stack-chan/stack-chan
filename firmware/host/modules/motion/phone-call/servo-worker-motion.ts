import type { M5StackChanServoDriver } from 'm5stackchan-servo-driver'
import SCServo from 'protocols/scservo'
import Time from 'time'
import Timer from 'timer'

const read = native('xs_phone_yaw_read')
const complete = native('xs_phone_yaw_complete')
const completePitch = native('xs_phone_pitch_complete')
const silenceMs = 300
const velocityCommand = 1
const stopCommand = 2
const pitchStepCommand = 3
const pitchHoldCommand = 4
const pitchStartDeadlineMs = 300
const pitchFinishDeadlineMs = 900
const degree = Math.PI / 180
const yawIMUSampleIntervalMs = 60
const yawUARTCheckIntervalMs = 160
const yawIMUFreshnessMs = 180
const yawSpeedLimitDegreesPerSecond = 54
const yawSpeedWindowMs = 250

export function startMotionControl(driver: M5StackChanServoDriver, readYawSpeed: () => number | undefined) {
  const packet = new Int32Array(5)
  let session = 0
  let applied = 0
  let lastStop = 0
  let expiredSeq = 0
  let expiredFault = 0
  let uartPending = false
  let stopping = false
  let blocked = false
  let motionStart: { seq: number; receivedAt: number } | undefined
  let speedWindowAt = 0
  let uartCheckAt = 0
  let progressAt = 0
  let weightedSpeed = 0
  let speedObservedMs = 0
  let previousSpeedAt = 0
  let previousSpeed = 0
  let peakSpeed = 0
  let imuPollAt = 0
  let imuDuty = 0
  let imuSampleAt: number | undefined
  let imuMissing = false
  let pitchRunning = false
  let pitchNeedsHold = false
  let closed = false
  let closePromise: Promise<void> | undefined
  let resolveClose: (() => void) | undefined

  // A timed-out read completes before the UART's recovery interval ends.
  const waitForBus = () => SCServo.withBusIdle(async () => {})

  function stepPitch(id: number, seq: number, receivedAt: number, command: number, direction: number) {
    pitchRunning = true
    const age = () => Time.delta(receivedAt, Time.ticks)
    const current = () => {
      read.call(null, packet.buffer)
      return !closed && packet[0] === id && packet[1] === seq && packet[3] === command
    }
    const finish = (result: number) => {
      pitchRunning = false
      if (!current()) return
      if (result === 1) pitchNeedsHold = false
      completePitch.call(null, id, seq, result)
      trace(`[servo-worker] pitch complete seq=${seq} sinceReceiptMs=${age()} result=${result}
`)
    }
    if (age() >= pitchStartDeadlineMs) return finish(-2)
    driver.readPitch((before) => {
      if (!current() || age() >= pitchStartDeadlineMs) return finish(-2)
      if (!before.success) return finish(-1)
      const step = command === pitchStepCommand
      const target = Math.max(-85 * degree, Math.min(-5 * degree, before.value - direction * (step ? 5 : 4) * degree))
      let observed = false
      let issued = false
      driver.applyPitch(
        target,
        step ? 0.25 : 0.2,
        (error) => {
          finish(!error ? 1 : age() >= (issued ? pitchFinishDeadlineMs : pitchStartDeadlineMs) ? -2 : -3)
        },
        {
          current: () => current() && age() < (issued ? pitchFinishDeadlineMs : pitchStartDeadlineMs),
          issued: () => {
            issued = pitchNeedsHold = true
            trace(`[servo-worker] pitch issued seq=${seq} sinceReceiptMs=${age()}
`)
          },
          sample: (actual) => {
            const change = (actual.p - before.value) / degree
            if (observed || change * -direction < 1) return
            observed = true
            trace(`[servo-worker] pitch moved seq=${seq} sinceReceiptMs=${age()} changeDeg=${change}
`)
          },
        },
      )
    })
  }

  function stop(seq: number, fault: number, explicit: boolean) {
    if (stopping) return
    stopping = true
    blocked = true
    expiredSeq = 0
    expiredFault = 0
    applied = 0
    imuDuty = 0
    imuSampleAt = undefined
    imuMissing = false
    const observedPeakSpeed = peakSpeed
    peakSpeed = 0
    const stoppedSession = session
    const finish = (error?: unknown) => {
      stopping = false
      const result = fault || (error == null ? 1 : 0)
      if (explicit && result === 1) blocked = false
      if (seq && (explicit || fault)) complete.call(null, stoppedSession, seq, result)
      trace(
        `[servo-worker] yaw stop seq=${seq} reason=${fault} confirmed=${error == null} peakDegPerSecond=${observedPeakSpeed}\n`,
      )
    }
    const brakeYaw = () =>
      driver.writeYawPWM(0, (error) => {
        if (error == null) finish()
        else void waitForBus().then(() => driver.restoreYawPWM((restoreError) => finish(restoreError ?? error)))
      })
    void waitForBus().then(() => {
      if (!pitchNeedsHold) return brakeYaw()
      pitchNeedsHold = false
      const holdFailed = (error: unknown) => {
        void waitForBus().then(() => driver.setTorque(false, () => finish(error)))
      }
      driver.readPitch((sample) => {
        if (!sample.success) return holdFailed(new Error('Pitch stop position unavailable'))
        driver.applyPitch(sample.value, 0, (error) => {
          if (error == null) brakeYaw()
          else holdFailed(error)
        })
      })
    })
  }

  function finishClosing() {
    if (uartPending || pitchRunning || stopping) return
    if (pitchNeedsHold) return stop(0, 0, false)
    Timer.clear(timer)
    void waitForBus().then(resolveClose)
  }

  function imuAge(now: number) {
    return imuSampleAt === undefined ? Infinity : Time.delta(imuSampleAt, now)
  }

  function requestStop(seq: number, fault: number) {
    expiredSeq = seq
    expiredFault = fault
  }

  function expireIMU(seq: number, age: number) {
    requestStop(seq, 2)
    trace(`[servo-worker] yaw IMU feedback expired seq=${seq} sinceSampleMs=${age}\n`)
  }

  function sampleIMU(seq: number, desired: number, now: number) {
    imuPollAt = now
    imuDuty = desired
    let signedSpeed: number | undefined
    let imuError: unknown
    try {
      signedSpeed = readYawSpeed()
    } catch (error) {
      imuError = error
    }
    const time = Time.ticks
    const age = imuAge(time)
    if ((applied || uartPending) && age >= yawIMUFreshnessMs) return expireIMU(seq, age)
    if (signedSpeed === undefined || !Number.isFinite(signedSpeed)) {
      const keepDuty = applied !== 0 && applied === desired
      if (!imuMissing) {
        trace(
          `[servo-worker] yaw IMU sample unavailable seq=${seq} sinceSampleMs=${age} keepDuty=${keepDuty}${imuError === undefined ? '' : `: ${String(imuError)}`}\n`,
        )
      }
      imuMissing = true
      if (!keepDuty) requestStop(seq, 2)
      return
    }
    const recovered = imuMissing
    imuMissing = false
    imuSampleAt = time
    const speed = Math.abs(signedSpeed)
    if (!applied) {
      previousSpeed = speed
      return
    }
    peakSpeed = Math.max(peakSpeed, speed)
    const elapsed = Time.delta(previousSpeedAt, time)
    const observed = recovered ? Math.min(elapsed, yawIMUSampleIntervalMs) : elapsed
    weightedSpeed += (recovered ? speed : (speed + previousSpeed) / 2) * observed
    speedObservedMs += observed
    previousSpeedAt = time
    previousSpeed = speed
    const windowMs = Time.delta(speedWindowAt, time)
    if (windowMs >= yawSpeedWindowMs) {
      const average = weightedSpeed / speedObservedMs
      if (average > yawSpeedLimitDegreesPerSecond) {
        trace(`[servo-worker] yaw overspeed seq=${seq} averageDegPerSecond=${average} windowMs=${windowMs}\n`)
        requestStop(seq, 3)
        return
      }
      speedWindowAt = time
      weightedSpeed = 0
      speedObservedMs = 0
    }
    if (speed >= 1) {
      progressAt = time
      if (motionStart) {
        const sinceReceiptMs = Time.delta(motionStart.receivedAt, time)
        trace(
          `[servo-worker] yaw moved seq=${motionStart.seq} speed=${speed} sinceReceiptMs=${sinceReceiptMs} signedDegPerSecond=${signedSpeed}\n`,
        )
        motionStart = undefined
      }
    } else if (Math.abs(applied) >= 0.25 && Time.delta(progressAt, time) >= 1000) {
      trace(
        `[servo-worker] yaw motion stalled seq=${seq} speed=${speed} sinceProgressMs=${Time.delta(progressAt, time)}\n`,
      )
      requestStop(seq, 4)
    }
  }

  const timer = Timer.repeat(() => {
    if (closed) return finishClosing()
    if (stopping) return
    read.call(null, packet.buffer)
    const [id, seq, at, command, value] = packet
    const now = Time.ticks
    if (session !== id) {
      if (pitchRunning || uartPending) return
      if (applied || pitchNeedsHold) return stop(0, 0, false)
      session = id
      lastStop = 0
      expiredSeq = 0
      expiredFault = 0
      blocked = false
    }
    if (pitchRunning) return
    if (command === stopCommand && seq !== lastStop) {
      if (uartPending) return
      lastStop = seq
      stop(seq, 0, true)
      return
    }
    const desired = value / 1000
    if (command === velocityCommand && !blocked && !expiredSeq) {
      const age = Time.delta(at, now)
      const feedbackAge = imuAge(now)
      if (age >= silenceMs) {
        requestStop(seq, 0)
        trace(`[servo-worker] yaw watchdog at ${age} ms\n`)
      } else if ((applied || uartPending) && feedbackAge >= yawIMUFreshnessMs) {
        expireIMU(seq, feedbackAge)
      } else if (imuDuty !== desired || Time.delta(imuPollAt, now) >= yawIMUSampleIntervalMs) {
        sampleIMU(seq, desired, now)
      }
    }
    if (expiredSeq && !uartPending) return stop(expiredSeq, expiredFault, false)
    if (command === pitchStepCommand || command === pitchHoldCommand) {
      if (!blocked && !uartPending && !applied && !pitchNeedsHold) stepPitch(id, seq, at, command, value)
      else completePitch.call(null, id, seq, -3)
      return
    }
    if (blocked || uartPending || command !== velocityCommand) return
    if (applied === desired && Time.delta(uartCheckAt, now) < yawUARTCheckIntervalMs) return
    const fresh = () => {
      read.call(null, packet.buffer)
      return (
        !closed &&
        packet[0] === id &&
        packet[3] === velocityCommand &&
        packet[4] === value &&
        Time.delta(packet[2], Time.ticks) < silenceMs &&
        !stopping &&
        !expiredSeq &&
        !blocked
      )
    }
    const imuReady = () => imuDuty === desired && !imuMissing && imuAge(Time.ticks) < yawIMUFreshnessMs
    if (applied !== desired && !imuReady()) return
    uartCheckAt = now
    uartPending = true
    driver.readYawSpeed((feedback) => {
      if (!fresh()) {
        uartPending = false
        return
      }
      // The PWM servo can report spurious speed spikes. Its response still verifies the UART.
      if (feedback.success === false) {
        uartPending = false
        trace(`[servo-worker] yaw UART feedback failed seq=${seq}: ${feedback.reason ?? 'unknown'}\n`)
        stop(seq, 2, false)
        return
      }
      if (applied === desired) {
        uartPending = false
        return
      }
      const issue = (velocity: number) => {
        driver.writeYawPWM(
          velocity < 0 ? velocity * 0.95 : velocity,
          (error) => {
            uartPending = false
            if (error != null) {
              if (fresh()) {
                if (velocity && !imuReady()) {
                  expireIMU(seq, imuAge(Time.ticks))
                  stop(seq, expiredFault, false)
                } else stop(seq, 5, false)
              }
              return
            }
            if (velocity && !applied) {
              const now = Time.ticks
              motionStart = { seq, receivedAt: at }
              speedWindowAt = progressAt = previousSpeedAt = now
              weightedSpeed = 0
              speedObservedMs = 0
              trace(`[servo-worker] yaw start seq=${seq} velocity=${velocity} sinceReceiptMs=${Time.delta(at, now)}\n`)
            }
            applied = velocity
          },
          () => fresh() && imuReady(),
        )
      }
      issue(applied && Math.sign(applied) !== Math.sign(desired) ? 0 : desired)
    })
  }, 20)
  return () =>
    (closePromise ??= new Promise<void>((resolve) => {
      closed = true
      resolveClose = resolve
      finishClosing()
    }))
}
