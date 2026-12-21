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
    ack(ackAtNewId ? newId : oldId)
    equal(last()[2], newId, 'lock targets new ID')
    ack(newId)
    assert(changed, 'flashId callback settles')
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
      trace('@@STACKCHAN_TEST:PASS@@\n')
    }, 20)
  }, 20)
}
NativeTimer.set(runTest, 100)
