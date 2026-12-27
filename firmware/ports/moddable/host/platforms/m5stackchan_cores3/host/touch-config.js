import 'config/i2c'
import Touch from 'M5StackCoreS3Touch'
import device from 'embedded:provider/builtin'

// SDK setup owns the AW9523B and rejects a second handle on the same bus.
// Keep its handle local to this board. SMBus.Async is inherited unchanged.
let expander
device.io.SMBus = class extends device.io.SMBus {
  constructor(options) {
    super(options)
    const bus = device.i2c.internal
    if (options.address === 0x58 && options.data === bus.data && options.clock === bus.clock) expander = this
  }
}

device.sensor.Touch = class {
  constructor(options) {
    trace('[m5stackchan-cores3] Touch provider init hz=400000 polling\n')
    const Digital = device.io.Digital
    const result = new Touch({
      ...options,
      interrupt: expander && Digital && { io: Digital, pin: 21, mode: Digital.Input, expander },
      sensor: { ...device.i2c.internal, io: device.io.SMBus, hz: 400_000 },
    })
    result.configure({ threshold: 20, active: false, timeout: 10 })
    // biome-ignore lint/correctness/noConstructorReturn: Moddable providers return peripheral instances.
    return result
  }
}
