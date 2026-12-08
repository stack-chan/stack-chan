type Acceleration = { x: number; y: number; z: number }
type DultPorts = {
  modelId?: Uint8Array
  manufacturer: Uint8Array
  model: Uint8Array
  firmwareVersion: number
  now(): number
  separated(): boolean
  identifier(): Uint8Array | undefined
  startSound(ms: number, done: () => void): boolean
  stopSound(): void
  indicate(connection: number, bytes: Uint8Array): void
  motionReady(): boolean
}
type MotionPorts = {
  random(): number
  sample(): Acceleration | undefined
  sleep?(): void
  ring(): boolean
  saveDue(seconds: number | undefined): void
}

const INVALID_COMMAND = 0xffff
const COMMAND_RESPONSE = 0x0302
const SOUND_COMPLETED = 0x0303
const GET_IDENTIFIER = 0x0404

function frame(opcode: number, operand: ArrayLike<number> = []) {
  const bytes = new Uint8Array(2 + operand.length)
  bytes[0] = opcode
  bytes[1] = opcode >>> 8
  bytes.set(operand, 2)
  return bytes
}

export class Dult {
  private identifiedAt?: number
  private sound?: { connection?: number }

  constructor(private readonly io: DultPorts) {}

  get identifyActive(): boolean {
    return this.identifiedAt !== undefined && this.io.now() - this.identifiedAt < 300000
  }

  get ready() {
    const { modelId, manufacturer, model, firmwareVersion } = this.io
    return (
      modelId instanceof Uint8Array &&
      modelId.length === 3 &&
      [manufacturer, model].every((name) => name instanceof Uint8Array && name.length > 0 && name.length <= 64) &&
      Number.isInteger(firmwareVersion) &&
      firmwareVersion >= 0 &&
      firmwareVersion <= 0xffffffff &&
      this.io.motionReady()
    )
  }

  identify() {
    this.identifiedAt = this.io.now()
  }

  disconnect(connection: number | undefined) {
    if (this.sound && this.sound.connection === connection) this.sound.connection = undefined
  }

  stopByUser() {
    const sound = this.sound
    if (!sound) return
    this.sound = undefined
    this.io.stopSound()
    if (sound.connection !== undefined) this.io.indicate(sound.connection, frame(SOUND_COMPLETED))
  }

  reset() {
    this.identifiedAt = undefined
    if (this.sound) {
      this.sound = undefined
      this.io.stopSound()
    }
  }

  write(connection: number | undefined, value: Uint8Array) {
    if (!this.ready || !this.io.modelId || connection === undefined) return
    const io = this.io
    const opcode = (value[0] ?? 0) | ((value[1] ?? 0) << 8)
    const send = (op: number, payload?: ArrayLike<number>) => io.indicate(connection, frame(op, payload))
    const status = (code: number) => send(COMMAND_RESPONSE, [opcode, opcode >>> 8, code, code >>> 8])
    if (value.length !== 2) return status(3)

    if (opcode === GET_IDENTIFIER) {
      if (!this.identifyActive) return status(INVALID_COMMAND)
      const payload = io.identifier()
      if (payload?.length !== 18) return status(INVALID_COMMAND)
      return send(0x0405, payload)
    }

    if (!io.separated()) return status(INVALID_COMMAND)
    switch (opcode) {
      case 0x0003:
        return send(0x0803, [0, 0, 0, 0, 0, ...io.modelId])
      case 0x0004:
        return send(0x0804, io.manufacturer)
      case 0x0005:
        return send(0x0805, io.model)
      case 0x0006:
        return send(0x0806, [1, 0, 0, 0, 0, 0, 0, 0])
      case 0x0007:
        return send(0x0807, [0, 0, 1, 0])
      case 0x0008:
        return send(0x0808, [11, 0, 0, 0])
      case 0x0009:
        return send(0x0809, [2])
      case 0x000a: {
        const version = io.firmwareVersion
        return send(0x080a, [version, version >>> 8, version >>> 16, version >>> 24])
      }
      case 0x000b:
        return send(0x080b, [2])
      case 0x0300: {
        if (this.sound) return status(1)
        const sound = { connection }
        this.sound = sound
        if (
          !io.startSound(12000, () => {
            if (this.sound !== sound) return
            this.sound = undefined
            if (sound.connection !== undefined) io.indicate(sound.connection, frame(SOUND_COMPLETED))
          })
        ) {
          this.sound = undefined
          return status(1)
        }
        return status(0)
      }
      case 0x0301:
        if (this.sound?.connection !== connection) return status(1)
        this.sound = undefined
        io.stopSound()
        return send(SOUND_COMPLETED)
      default:
        return status(INVALID_COMMAND)
    }
  }
}

const HOUR = 3600000
const ANGLE_COS = Math.cos((10 * Math.PI) / 180)

function normalized(sample: Acceleration | undefined) {
  if (!sample) throw new Error('No accelerometer reading')
  const { x, y, z } = sample
  const length = Math.sqrt(x * x + y * y + z * z)
  if (!(length > 0) || !Number.isFinite(length)) throw new Error('No accelerometer reading')
  return [x / length, y / length, z / length]
}

export class DultMotion {
  private baseline?: number[]
  private next?: number
  private sounds = 0
  private movingMs = 0
  private fast = false
  private sampledAt = 0

  constructor(private readonly io: MotionPorts) {}

  suspend() {
    this.io.sleep?.()
    this.baseline = undefined
    this.sounds = 0
    this.movingMs = 0
    this.fast = false
  }

  tick(ms: number, separated: boolean, savedDue?: number) {
    if (!separated) {
      if (this.next !== undefined || savedDue !== undefined) {
        this.suspend()
        this.next = undefined
        this.io.saveDue(undefined)
      }
      return
    }
    if (this.next === undefined) {
      if (savedDue !== undefined && Number.isInteger(savedDue) && savedDue >= 0) this.next = savedDue * 1000
      else {
        this.next = ms + (8 + this.io.random() * 16) * HOUR
        this.io.saveDue(Math.ceil(this.next / 1000))
      }
      this.sounds = 0
      this.movingMs = 0
    }
    if (ms < this.next) return
    const vector = normalized(this.io.sample())
    if (this.baseline) {
      const alignment = this.baseline.reduce((sum, x, i) => sum + x * vector[i], 0)
      if (alignment <= ANGLE_COS) {
        if (this.fast) this.movingMs += Math.min(ms - this.sampledAt, 500)
        this.fast = true
        this.baseline = vector
        if (this.io.ring()) this.sounds++
      }
    } else this.baseline = vector
    if (this.sounds >= 10 || this.movingMs >= 20000) {
      this.suspend()
      this.next = ms + 6 * HOUR
      this.io.saveDue(Math.ceil(this.next / 1000))
    } else this.next = ms + (this.fast ? 500 : 10000)
    this.sampledAt = ms
  }
}
