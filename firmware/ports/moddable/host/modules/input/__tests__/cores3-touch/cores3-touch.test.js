import FT6206 from 'cores3-touch'
import { equal } from 'testing/assert'
import Touch from 'touch'

let high = 1
let closed = 0
let touched = false
let afterRead
let deferRead
let afterRelease
let pinReads = 0
const ports = []
const phases = []

class Pin {
  read() {
    pinReads++
    return high
  }

  close() {
    closed++
  }
}

class Bus {
  readUint8(register, done) {
    done(null, register === 0xa8 ? 17 : 6)
  }

  writeUint8(_register, _value, done) {
    done?.()
  }

  readBuffer(_register, data, done) {
    const complete = () => {
      data[0] = touched ? 1 : 0
      done()
      afterRead?.()
    }
    if (!deferRead) return complete()
    const hold = deferRead
    deferRead = undefined
    hold(complete)
  }

  close() {}
}

function open(readUint8, io = Pin) {
  class Controller extends FT6206 {
    constructor(options) {
      super({
        ...options,
        sensor: { io: { Async: Bus } },
        interrupt: { io, expander: { readUint8 } },
      })
    }
  }
  const screen = new Touch(Controller)
  screen.onEvent = ({ phase }) => {
    phases.push(phase)
    // Another idle tick can run before the simulator resumes the awaiting test.
    if (phase === 'ended') afterRelease?.(pinReads)
  }
  return screen
}

// Wait for the driver's own timer, so assertions don't depend on simulator load.
function nextRead() {
  return new Promise((resolve) => {
    afterRead = resolve
  })
}

function nextRelease() {
  return new Promise((resolve) => {
    afterRelease = resolve
  })
}

async function run() {
  const screen = open((port) => {
    ports.push(port)
    if (port === 1) high = 1
  })
  await nextRead()
  equal(pinReads, 0, 'first sample is unconditional')
  for (let i = 0; i < 3; i++) await nextRead()
  equal(pinReads, 3, 'a line stuck high at startup cannot suppress polling')
  equal(ports.length, 0, 'quiet ticks do not touch the expander')

  high = 0
  await nextRead()
  equal(ports.join(','), '0,1', 'acknowledge both input ports')
  equal(phases.length, 0, 'an unrelated interrupt cannot create a touch')
  const afterNoise = pinReads
  await nextRead()
  equal(pinReads - afterNoise, 1, 'an unrelated interrupt cannot enable skipping')

  high = 0
  touched = true
  await nextRead()
  equal(phases.join(','), 'began', 'a low hint triggers a real contact read')
  const duringTouch = pinReads
  await nextRead()
  touched = false
  const atRelease = await nextRelease()
  equal(atRelease, duringTouch, 'contact and release debounce bypass the idle gate')
  equal(phases.join(','), 'began,moved,ended', 'one release after motion')

  await nextRead()
  const beforeIdle = pinReads
  for (let i = 0; i < 10; i++) await nextRead()
  equal(pinReads - beforeIdle, 20, 'ten reads over twenty quiet ticks after a confirmed contact')
  equal(ports.join(','), '0,1,0,1', 'no expander reads on a quiet line')

  touched = true
  await nextRead()
  equal(phases.at(-1), 'began', 'a contact missed by GPIO21 is caught on the fallback read')
  touched = false
  await nextRelease()
  await nextRead()
  const afterMiss = pinReads
  for (let i = 0; i < 3; i++) await nextRead()
  equal(pinReads - afterMiss, 3, 'a missed contact restores polling on every tick')

  // Start a read during release debounce and complete it after the release event.
  high = 0
  touched = true
  await nextRead()
  const afterLow = pinReads
  touched = false
  const release = nextRelease()
  await nextRead()
  const complete = await new Promise((resolve) => {
    deferRead = resolve
  })
  equal(await release, afterLow, 'the pending read started without sampling GPIO21')
  touched = true
  complete()
  equal(phases.at(-1), 'began', 'the delayed result starts a new contact')
  touched = false
  await nextRelease()
  await nextRead()
  const afterDelay = pinReads
  for (let i = 0; i < 3; i++) await nextRead()
  equal(pinReads - afterDelay, 3, 'a delayed read cannot reuse an earlier low hint')

  screen.close()
  equal(closed, 1, 'closing the driver releases its pin')

  high = 0
  for (const acknowledge of [
    () => {},
    () => {
      throw new Error('injected expander failure')
    },
  ]) {
    const before = closed
    const fallback = open(acknowledge)
    await nextRead()
    await nextRead()
    equal(closed, before + 1, 'stuck low or failed acknowledgement disables the hint')
    const disabled = pinReads
    await nextRead()
    await nextRead()
    equal(pinReads, disabled, 'ordinary polling continues without further acknowledgements')
    fallback.close()
    equal(closed, before + 1, 'pin is closed exactly once')
  }
  class BusyPin {
    constructor() {
      throw new Error('injected busy pin')
    }
  }
  phases.length = 0
  const busy = open(() => ports.push('busy'), BusyPin)
  const beforeBusy = ports.length
  await nextRead()
  touched = true
  await nextRead()
  equal(ports.length, beforeBusy, 'leave the shared interrupt alone if the pin is in use')
  equal(phases.at(-1), 'began', 'an unavailable pin cannot prevent touch detection')
  busy.close()
  trace('@@STACKCHAN_TEST:PASS@@\n')
}

run().catch((error) => {
  trace(`@@STACKCHAN_TEST:FAIL@@\n${error}\n`)
})
