import Serial, * as SerialNamespace from 'embedded:io/serial'
import * as ConfigNamespace from 'mc/config'
import { assert, equal } from 'testing/assert'
import Timer, * as TimerNamespace from 'testing/fakes/timer'
import NativeTimer from 'timer'

const modules = {
  timer: { namespace: TimerNamespace },
  'embedded:io/serial': { namespace: SerialNamespace },
  'mc/config': { namespace: ConfigNamespace },
}
for (const name of [
  'protocols/scservo',
  'single-wait-slot',
  'servo-command-error',
  'payload-buffer',
  'm5stackchan-servo',
  'm5stackchan-servo-driver',
  'scservo-driver',
  'domain-values',
  'gaze-tracking-state',
  'motion-controller',
  'stackchan-util',
  'mac-address',
  'py32-io-expander',
])
  modules[name] = { source: name }
const compartment = new Compartment({ globals: { trace }, modules, resolveHook: (name) => name })
const SCServo = compartment.importNow('protocols/scservo').default
const { M5StackChanServoDriver } = compartment.importNow('m5stackchan-servo-driver')
const { SCServoDriver } = compartment.importNow('scservo-driver')

function response(id, payload = [], status = 0) {
  const body = [id, payload.length + 2, status, ...payload]
  return [255, 255, ...body, ~body.reduce((a, b) => a + b, 0) & 255]
}
function ack(id, payload) {
  Serial.instance.inject(response(id, payload))
  Timer.advance(0)
}
function last() {
  return Serial.instance.writes.at(-1)
}

function failTimerOnce(delayMs, run) {
  const set = Timer.set
  let failed = false
  Timer.set = (callback, delay) => {
    if (delay !== delayMs) return set(callback, delay)
    Timer.set = set
    failed = true
    throw new Error('add failed')
  }
  try {
    run()
  } finally {
    Timer.set = set
  }
  assert(failed, 'expected timer allocation attempt')
}

function testCommandTimerFailures(pan) {
  const serial = Serial.instance
  for (const retry of [false, true]) {
    let failures = 0
    let completed = 0
    const before = serial.writes.length
    if (retry) serial.failures = 1
    failTimerOnce(retry ? 1 : 120, () => {
      pan.setTorque(true, (error) => {
        equal(error?.message, 'add failed', 'timer allocation failure is reported')
        failures++
      })
    })
    pan.setTorque(false, (error) => {
      assert(error == null, 'OFF after timer failure succeeds')
      completed++
    })
    if (!retry) {
      Timer.advance(19)
      serial.inject(response(1))
      equal(serial.writes.length, before + 1, 'late ACK cannot reach the next command')
      Timer.advance(1)
    } else Timer.advance(0)
    equal(serial.writes.length, before + (retry ? 1 : 2), 'next write is not blocked by stale state')
    equal(completed, 0, 'OFF still awaits its own ACK')
    ack(1)
    equal(completed, 1, 'OFF completion once')
    equal(failures, 1, 'failed command completes once')
  }

  let completed = 0
  const before = serial.writes.length
  failTimerOnce(0, () =>
    pan.setRawPosition(512, (error) => {
      assert(error == null, 'optional poll failure does not fail the write')
      completed++
    }),
  )
  pan.setTorque(false, () => completed++)
  Timer.advance(0)
  equal(completed, 0, 'position still awaits a response')
  equal(serial.writes.length, before + 1, 'position keeps the bus')
  ack(1)
  equal(completed, 1, 'normal readable event still settles position')
  ack(1)
  equal(completed, 2, 'next command completes once')
}

function testReleaseTimerFailure(driver, rotation, failExchange) {
  const serial = Serial.instance
  const before = serial.writes.length
  let released = 0
  let completed = 0
  let failure
  let late = false
  if (failExchange) {
    Timer.set(() => {
      late = true
      serial.inject(response(1))
    }, 19)
  }
  failTimerOnce(failExchange ? 20 : 0, () => {
    driver.applyRotation(rotation, 0.15, (error) => {
      completed++
      failure = error
    })
    driver.setTorque(false, (error) => {
      assert(error == null, 'queued OFF reports success')
      released++
    })
  })
  equal(completed, 1, 'timer failure preserves the original completion')
  equal(failure?.protocol, failExchange ? 'scservo' : undefined, 'exchange outcome is preserved')
  equal(late, failExchange, 'wait for late ACK before starting OFF')
  equal(serial.writes.length, before + 1, 'only pan OFF has started')
  equal(last()[2], 1, 'stale ACK did not advance OFF to tilt')
  ack(1)
  equal(last()[2], 2, 'tilt OFF starts after pan ACK')
  ack(2)
  equal(released, 1, 'OFF completes exactly once')
}

function testBufferedReleaseFailure(pan) {
  let completed = 0
  pan.setTorque(true, (error) => {
    assert(error == null, 'buffered ACK completes the first write')
    completed++
    pan.setTorque(false, (nextError) => {
      assert(nextError == null, 'next write receives its own ACK')
      completed++
    })
  })
  Serial.instance.incoming.push(...response(1), ...response(1))
  failTimerOnce(0, () => Timer.advance(120))
  equal(completed, 1, 'neither the stale ACK nor the old timeout settles the new write')
  ack(1)
  equal(completed, 2, 'fresh ACK completes the second write')
}

function testChainedReleaseFailures(driver, rotation) {
  const set = Timer.set
  let completed = 0
  let notifying = false
  const next = (error) => {
    assert(error == null, 'write succeeds without a release timer')
    assert(!notifying, 'queued write must not re-enter its predecessor')
    notifying = true
    if (++completed < 32) driver.applyRotation(rotation, 0.15, next)
    notifying = false
  }
  Timer.set = () => {
    throw new Error('add failed')
  }
  try {
    driver.applyRotation(rotation, 0.15, next)
  } finally {
    Timer.set = set
  }
  equal(completed, 32, 'all chained writes finish once')
}

function runTest() {
  const pan = new SCServo({ id: 1 })
  const tilt = new SCServo({ id: 2 })
  const serial = Serial.instance
  let completed = 0
  // Noise received while idle can leave a syntactically valid partial frame.
  // Neither it nor an unread old ACK may settle or corrupt the next command.
  serial.inject([255, 255, 1, 8, 0])
  serial.incoming.push(...Array(160).fill(0), ...response(1))
  pan.setTorque(true, () => tilt.setTorque(true, () => completed++))
  pan.readRawPosition(() => completed++)
  equal(serial.writes.length, 1, 'only the first command is on the bus')
  serial.options.onReadable.call(serial, serial.incoming.length)
  equal(completed, 0, 'buffered stale ACK cannot settle the new command')
  ack(1)
  equal(serial.writes.length, 2, 'one queued command starts after ACK')
  equal(last()[4], 2, 'FIFO keeps the already queued read before the chained tilt write')
  serial.inject(response(1))
  equal(serial.writes.length, 2, 'write ACK cannot settle a read')
  ack(1, [0, 10])
  equal(last()[2], 2, 'tilt starts after pan read response')
  equal(completed, 1, 'only pan read is complete')
  ack(2)
  equal(completed, 2, 'both operations completed')

  pan.setTorque(true, () => completed++)
  serial.inject([0, ...response(1).slice(0, 3)])
  serial.inject(response(1).slice(3))
  Timer.advance(0)
  equal(completed, 3, 'one noise byte followed by a split ACK is accepted')
  pan.setTorque(false, () => completed++)
  serial.inject([255, 255, 255, ...response(1).slice(2)])
  Timer.advance(0)
  equal(completed, 4, 'extra header byte does not lose synchronization')

  for (const length of [0, 1, 61, 255]) {
    pan.setTorque(false, () => completed++)
    serial.inject([255, 255, 1, length, ...response(1)])
    Timer.advance(0)
  }
  equal(completed, 8, 'invalid lengths cannot trap the parser')
  pan.setTorque(false, () => completed++)
  const broken = response(1)
  broken[broken.length - 1] ^= 1
  serial.inject([...broken, ...response(2), ...response(1)])
  Timer.advance(0)
  equal(completed, 9, 'checksum and wrong-ID responses are ignored')

  // A received ACK must win even if XS dispatches the timeout timer before
  // the queued Serial.onReadable callback.
  let bufferedCompleted = 0
  pan.setTorque(false, (error) => {
    assert(error == null, 'buffered ACK settles the write before timeout')
    bufferedCompleted++
  })
  serial.incoming.push(...Array(160).fill(0), ...response(1))
  Timer.advance(120)
  equal(bufferedCompleted, 1, 'already received ACK is accepted')
  serial.inject([])
  equal(bufferedCompleted, 1, 'delayed readable event cannot complete twice')
  Timer.advance(0)

  let timeouts = 0
  pan.setTorque(true, (error) => {
    assert(error != null, 'missing ACK reports an error')
    timeouts++
    tilt.setTorque(false, () => completed++)
  })
  const beforeTimeout = serial.writes.length
  Timer.advance(120)
  equal(timeouts, 1, 'timeout fires once')
  equal(serial.writes.length, beforeTimeout, 'callback cannot bypass recovery')
  serial.inject(response(1))
  Timer.advance(19)
  equal(serial.writes.length, beforeTimeout, 'recovery still owns the bus')
  Timer.advance(1)
  equal(serial.writes.length, beforeTimeout + 1, 'queued command starts after recovery')
  ack(2)
  equal(completed, 10, 'late ACK did not settle the next operation')

  testCommandTimerFailures(pan)
  testBufferedReleaseFailure(pan)

  const retiring = new SCServo({ id: 48 })
  let locked = false
  retiring.flashId(49, (error) => {
    locked = error == null
  })
  ack(48)
  retiring.teardown()
  for (const id of [48, 49]) {
    let rejected = false
    try {
      new SCServo({ id })
    } catch {
      rejected = true
    }
    assert(rejected, 'teardown reserves both addresses until the ID transaction completes')
  }
  ack(49)
  equal(last()[5], 48, 'finish locking the confirmed ID before detaching')
  ack(49)
  assert(locked, 'the pending operation can still receive its replies')
  const replacement = new SCServo({ id: 49 })
  retiring.teardown()
  let released = false
  replacement.setTorque(false, (error) => {
    released = error == null
  })
  ack(49)
  assert(released, 'stale teardown leaves the new owner registered')
  replacement.teardown()
  new SCServo({ id: 48 }).teardown()

  const beforeInvalid = serial.writes.length
  for (const invalid of [-1, 1.5, 254, 257]) {
    let failure
    pan.flashId(invalid, (error) => {
      failure = error
    })
    assert(failure != null, 'invalid or broadcast ID rejected')
  }
  equal(serial.writes.length, beforeInvalid, 'invalid IDs never unlock EEPROM')

  const silent = new SCServo({ id: 52, awaitWriteResponse: false })
  let confirmed = false
  silent.flashId(53, (error) => {
    confirmed = error == null
  })
  Timer.advance(0)
  equal(last()[4], 2, 'no-write-ACK mode verifies the new ID by reading')
  equal(last()[2], 53, 'readback targets the requested ID')
  ack(53, [53])
  assert(confirmed, 'readback confirms the ID before returning')
  equal(last()[5], 48, 'no-write-ACK mode still restores the lock')
  silent.teardown()

  for (const actual of [51, 50, undefined]) {
    const servo = new SCServo({ id: 50 })
    let calls = 0
    let failure
    servo.flashId(51, (error) => {
      calls++
      failure = error
    })
    ack(50)
    equal(last()[5], 5, 'write ID')
    let off = 0
    servo.setTorque(false, (error) => {
      assert(error == null, 'queued torque uses confirmed ID')
      off++
    })
    Timer.advance(120)
    Timer.advance(20)
    equal(last()[2], 51, 'probe candidate ID after lost write ACK')
    equal(last()[4], 2, 'read instead of repeating EEPROM write')
    equal(last()[5], 5, 'read ID register')
    equal(last()[6], 1, 'read exactly one ID byte')
    ack(51)
    equal(calls, 0, 'a delayed write ACK cannot answer the probe')
    if (actual !== 51) {
      Timer.advance(120)
      Timer.advance(20)
      equal(last()[2], 50, 'try original address when candidate is silent')
      equal(last()[4], 2, 'read original ID')
    }
    if (actual !== undefined) {
      ack(actual, [actual])
      equal(last()[2], actual, 'lock only the verified address')
      equal(last()[5], 48, 'lock before the queued torque write')
      equal(last()[6], 1, 'restore EEPROM lock')
      equal(calls, 0, 'flash waits for lock ACK')
      ack(actual)
    } else {
      Timer.advance(120)
      Timer.advance(20)
    }
    equal(calls, 1, 'lost ID ACK settles once')
    equal(failure == null, actual === 51, 'only readback of the requested ID confirms success')
    equal(servo.id, actual ?? 50, 'retain the last known ID')
    equal(last()[2], actual ?? 50, 'queued torque resolves the ID at dispatch')
    equal(last()[5], 40, 'queued torque resumes')
    ack(actual ?? 50)
    equal(off, 1, 'queued torque settled once')
    servo.teardown()
    for (const id of [50, 51]) new SCServo({ id }).teardown()
  }

  for (const ackAtNewId of [false, true]) {
    const oldId = pan.id
    const newId = oldId + 10
    let changed = false
    pan.flashId(newId, (error) => {
      assert(error == null, 'ID change succeeds')
      changed = true
    })
    ack(oldId)
    equal(last()[2], oldId, 'queued ID write targets old ID')
    equal(last()[5], 5, 'ID write register')
    let off = false
    pan.setTorque(false, (error) => {
      off = error == null
    })
    ack(ackAtNewId ? newId : oldId)
    equal(last()[2], newId, 'lock targets new ID')
    equal(last()[5], 48, 'lock precedes torque')
    ack(newId)
    assert(changed, 'flashId callback settles')
    equal(last()[2], newId, 'torque queued before ACK uses new ID')
    ack(newId)
    assert(off, 'queued torque succeeds')
  }

  for (const failLock of [false, true]) {
    const servo = new SCServo({ id: 50 })
    let error
    servo.flashId(51, (value) => {
      error = value
    })
    ack(50)
    if (failLock) {
      ack(51)
      ack(50)
      assert(error === undefined && last()[5] === 48, 'old ID cannot acknowledge the new ID lock')
    }
    serial.inject(response(51, [], 3))
    if (!failLock) {
      Timer.advance(0)
      equal(last()[2], 50, 'rejection keeps old ID')
      equal(last()[5], 48, 'rejection still restores lock')
      ack(50)
    }
    equal(
      error.message,
      `scservo status 3 id=${failLock ? 51 : 50} command=3 address=${failLock ? 48 : 5}`,
      'ID change failure',
    )
    equal(servo.id, failLock ? 51 : 50, 'last acknowledged ID')
    Timer.advance(0)
    let finished = false
    servo.setTorque(false, () => {
      finished = true
    })
    ack(failLock ? 50 : 51)
    assert(!finished, 'retired ID cannot settle the next operation')
    ack(servo.id)
    assert(finished, 'confirmed ID still accepts replies')
    servo.teardown()
    for (const id of [50, 51]) new SCServo({ id }).teardown()
  }

  // Preserve the existing retry for Serial.write throwing (not ACK timeout).
  serial.failures = 1
  tilt.setTorque(true, () => completed++)
  Timer.advance(1)
  ack(2)
  equal(completed, 11, 'write exception retry remains supported')
  for (const status of [0, 2, 3, 4]) {
    let outcome = 'pending'
    tilt.setTorque(false, (error) => {
      outcome = error == null ? 'ok' : error.message
    })
    serial.inject(last())
    equal(outcome, 'pending', 'write echo cannot acknowledge torque OFF')
    serial.inject(response(2, [], status))
    equal(outcome, status === 0 ? 'ok' : `scservo status ${status} id=2 command=3 address=40`, 'write status')
    Timer.advance(0)

    let read
    tilt.readRawPosition((value) => {
      read = value
    })
    serial.inject(last())
    assert(read === undefined, 'full read echo has the expected response length but is ignored')
    serial.inject(response(2, [], 4))
    assert(read === undefined, 'a write-shaped alarm cannot complete a pending read')
    serial.inject(response(2, [0, 10], status))
    equal(read.success, status === 0, 'read status')
    if (status !== 0) equal(read.reason, `scservo status ${status} id=2 command=2 address=56`, 'read error')
    Timer.advance(0)
  }

  for (const corrupt of [false, true]) {
    let failure
    tilt.setTorque(false, (error) => {
      failure = error
    })
    if (corrupt) {
      const frame = response(2, [], 4)
      frame[frame.length - 1] ^= 1
      serial.inject(frame)
    }
    Timer.advance(119)
    assert(failure === undefined, 'missing or corrupt response leaves the waiter pending')
    Timer.advance(1)
    equal(failure.message, 'scservo command timed out after 120ms', 'transport timeout')
    Timer.advance(20)
  }
  pan.teardown()
  tilt.teardown()

  for (const [Driver, panId] of [
    [M5StackChanServoDriver, 40],
    [SCServoDriver, 42],
  ]) {
    const driver = new Driver({
      panId,
      tiltId: panId + 1,
      servoPower: { type: 'none' },
      serial: { port: 1, receive: 7, transmit: 6 },
    })
    let result
    driver.setTorque(false, (error) => {
      result = error
    })
    equal(last()[2], panId, 'release begins with pan')
    Timer.advance(120)
    Timer.advance(20)
    equal(last()[2], panId + 1, 'tilt OFF is attempted despite pan timeout')
    ack(panId + 1)
    assert(result != null, 'original OFF failure is preserved')

    for (const panStatus of [0, 2]) {
      result = undefined
      driver.setTorque(false, (error) => {
        result = error
      })
      serial.inject(response(panId, [], panStatus))
      Timer.advance(0)
      equal(last()[2], panId + 1, 'tilt OFF follows a pan status response')
      equal(last()[5], 40, 'tilt torque register')
      equal(last()[6], 0, 'tilt torque OFF')
      assert(result === undefined, 'both axes finish before reporting status')
      serial.inject(response(panId + 1, [], 4))
      const failedId = panStatus ? panId : panId + 1
      equal(result.message, `scservo status ${panStatus || 4} id=${failedId} command=3 address=40`, 'first OFF error')
      Timer.advance(0)
    }
  }
  const axis = new SCServo({ id: 60 })
  const write = serial.write.bind(serial)
  let acknowledged = 0
  serial.write = (bytes) => {
    write(bytes)
    serial.incoming.push(...response(60))
  }
  axis.setRawPosition(510, (error) => {
    assert(error == null, 'buffered position ACK succeeds without onReadable')
    acknowledged++
    axis.setRawPosition(512, (error) => {
      assert(error == null, 'next position ACK succeeds')
      acknowledged++
    })
  })
  Timer.advance(0)
  NativeTimer.set(() => {
    equal(acknowledged, 2, 'chained positions finish without advancing to the timeout')
    serial.write = write
    const calls = []
    let status = 0
    let canceled = 0
    let steps
    const exchange = Object.assign(
      (id, raw, ms) => {
        calls.push([id, raw, ms])
        return status
      },
      {
        start(values) {
          steps = new Uint16Array(values)
          return 0
        },
        cancel() {
          canceled++
          return status
        },
        finish() {
          return status
        },
      },
    )
    const driver = new M5StackChanServoDriver({ servoPower: { type: 'none' }, exchange })
    const frames = new Float32Array([0, 0, -0.4, 200, 0, -0.5, 500, 0.1, 0])
    let completed = 0
    const play = () =>
      driver.playNeckSequence(frames, 700, (error) => {
        assert(!error, 'sequence succeeds')
        completed++
      })
    let torqueReady = false
    driver.setTorque(true, (error) => {
      assert(error == null, 'torque succeeds')
      torqueReady = true
    })
    ack(1)
    serial.inject(response(2))
    assert(torqueReady, 'torque completion precedes deferred bus release')
    equal(driver.playNeckSequence, undefined, 'Scene uses queued poses until the torque ACK drains')
    Timer.advance(0)
    const cancel = play()
    equal(steps.length, 9, 'all axes for three poses')
    equal(steps[6], 500, 'third cue time')
    equal(steps[8], 636, 'pitch clamps to calibrated minimum')
    Timer.advance(100)
    cancel()
    play()
    Timer.advance(699)
    equal(completed, 1, 'stale timer cannot finish next playback')
    Timer.advance(1)
    equal(completed, 2, 'natural completion once')
    equal(canceled, 1, 'native commands canceled once')
    let cancelFailure
    const interrupt = driver.playNeckSequence(frames, 700, (error) => {
      cancelFailure = error
    })
    status = -1
    interrupt()
    equal(cancelFailure?.protocol, 'scservo', 'cancel reports a lost ACK from an earlier step')
    equal(driver.playNeckSequence, undefined, 'do not reserve while a stale ACK could arrive')
    Timer.advance(20)
    status = 0
    const rotation = { y: 0, p: -Math.PI / 6, r: 0 }
    let finished = 0
    driver.applyRotation(rotation, 0.15, (error) => {
      assert(error == null, 'both axes acknowledged')
      finished++
    })
    equal(finished, 1, 'idle bus completes both axes synchronously')
    equal(calls[0][0], 1, 'pan sent first')
    equal(calls[1].join(','), '2,716,150', 'calibrated tilt with requested duration')
    status = -1
    let failure
    driver.applyRotation(rotation, 0.15, (error) => {
      failure = error
    })
    // Drain the queued command after releasing the previous two-axis write.
    Timer.advance(0)
    NativeTimer.set(() => {
      equal(failure?.protocol, 'scservo', 'missing ACK fails')
      equal(calls.length, 3, 'pan timeout prevents tilt')
      Timer.advance(20)
      driver.setTorque(false)
      equal(last()[2], 1, 'torque release after recovery')
      ack(1)
      ack(2)
      testReleaseTimerFailure(driver, rotation, true)
      status = 0
      testReleaseTimerFailure(driver, rotation, false)
      testChainedReleaseFailures(driver, rotation)
      trace('@@STACKCHAN_TEST:PASS@@\n')
    }, 20)
  }, 20)
}
NativeTimer.set(runTest, 100)
