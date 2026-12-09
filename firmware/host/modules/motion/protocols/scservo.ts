import Serial from 'embedded:io/serial'
import { guardedServoRead, servoReadRecoveryMs } from 'guarded-servo-read'
import config from 'mc/config'

import { ServoBus } from 'servo-bus'
import { CommandTimeoutError } from 'servo-command-error'
import { ServoReadWindow } from 'servo-read-window'
import SingleWaitSlot from 'single-wait-slot'
import Time from 'time'
import Timer from 'timer'

type Maybe<T> =
  | {
      success: true
      value: T
    }
  | {
      success: false
      reason?: string
    }

export type SCServoGoalTimeMilliseconds = number

// utilities
function clamp(v: number, min: number, max: number): number {
  return Math.max(min, Math.min(max, v))
}
function le(v: number): [number, number] {
  return [(v & 0xff00) >> 8, v & 0xff]
}
function el(h: number, l: number) {
  return ((h << 8) & 0xff00) + (l & 0xff)
}

const BROADCAST_ID = 0xfe // 254
// biome-ignore lint/correctness/noUnusedVariables: constant for future use
const MAX_ID = 0xfc // 252
// biome-ignore lint/correctness/noUnusedVariables: constant for future use
const SCS_END = 0

const COMMAND = {
  RESPONSE: 0x00,
  // NOTE: Some servo returns response with command 0x01. Dunno why.
  RESPONSE_ALT: 0x01,
  WRITE: 0x03,
  READ: 0x02,
} as const
type Command = (typeof COMMAND)[keyof typeof COMMAND]

const ADDRESS = {
  ID: 5,
  ANGLE_LIMITS: 9,
  OFFSET: 31,
  TORQUE_ENABLE: 40,
  GOAL_ACC: 41,
  GOAL_POSITION: 42,
  GOAL_TIME: 44,
  LOCK: 48,
  PRESENT_POSITION: 56,
  PRESENT_SPEED: 58,
} as const
type Address = (typeof ADDRESS)[keyof typeof ADDRESS]

type ServoReply = Uint8Array | Error

class PacketHandler extends Serial {
  #callbacks = new Map<number, (reply: ServoReply) => void>()
  #snapshot = new Uint8Array(128)
  #window = new ServoReadWindow()
  #recipient: number
  expectReply(id: number, size: number): boolean {
    if (this.#window.waiting) return false
    while (this.read(this.#snapshot) === this.#snapshot.length) {}
    this.#recipient = id
    return this.#window.begin(id, size)
  }
  sent(packet: Uint8Array) {
    this.#window.sent(packet)
  }
  resetReply(id: number) {
    this.#window.reset(id)
  }
  drainBuffered(): void {
    const count = this.read(this.#snapshot) as number | undefined
    for (let i = 0; i < (count ?? 0); i++) {
      const reply = this.#window.push(this.#snapshot[i])
      if (reply !== undefined) {
        this.#callbacks.get(this.#recipient)?.(reply)
        break
      }
    }
  }
  constructor(option) {
    super({
      ...option,
      format: 'buffer',
      onReadable(this: PacketHandler) {
        this.drainBuffered()
      },
    })
  }
  hasCallbackOf(id: number): boolean {
    return this.#callbacks.has(id)
  }
  registerCallback(id: number, callback: (reply: ServoReply) => void) {
    this.#callbacks.set(id, callback)
  }
  removeCallback(id: number) {
    this.#callbacks.delete(id)
  }
}

/**
 * calculates checksum of the SCS packets
 * @param arr packet array except checksum
 * @returns checksum number
 */
function checksum(buffer: Uint8Array, length: number): number {
  let sum = 0
  for (let i = 2; i < length; i++) {
    sum += buffer[i]
  }
  const cs = ~(sum & 0xff)
  // trace(`>>>checksum is ${new Uint8Array([cs])[0]}: ${arr}\n`)
  return cs
}

type SCServoConstructorParam = {
  id: number
  awaitWriteResponse?: boolean
  guardedReads?: boolean
  serial?: Partial<{
    receive: number
    transmit: number
    baud: number
    port: number
  }>
}
type CommandCallback = (values: Uint8Array | undefined) => void
type ErrorCallback = (error: unknown) => void
type CompletionCallback = (error?: unknown) => void
type ResultCallback<T> = (result: Maybe<T>) => void
const COMMAND_BUSY_ERROR = 'command is already waiting for response'
const COMMAND_TIMEOUT_MS = 120
const COMMAND_RECOVERY_DELAY_MS = 20

function reasonFromError(error: unknown): string {
  if (error && typeof error === 'object' && 'message' in error) {
    return String((error as { message: unknown }).message)
  }
  return String(error)
}

function failureFromError<T>(error: unknown): Maybe<T> {
  return {
    success: false,
    reason: reasonFromError(error),
  }
}

function deferNoResponseResult(onResult: CommandCallback): void {
  // The M5StackChan driver chains pan/tilt writes. Keep no-response writes off the
  // current Serial.onReadable stack so nested callbacks cannot exhaust the XS stack.
  Timer.set(() => onResult(undefined), 0)
}

const bus = new ServoBus((run, delay) => Timer.set(run, delay))
let packetHandler: PacketHandler = null
let packetHandlerSerialKey: string | null = null
class SCServo {
  #id: number
  #onCommandRead: (reply: ServoReply) => void
  #txBuf: Uint8Array
  #waitSlot: SingleWaitSlot<ServoReply>
  #offset: number
  #awaitWriteResponse: boolean
  #guarded: boolean
  #isWriting = false
  constructor({
    id,
    awaitWriteResponse = true,
    guardedReads = false,
    serial: serialOverride,
  }: SCServoConstructorParam) {
    this.#id = id
    this.#guarded = guardedReads
    this.#waitSlot = new SingleWaitSlot<ServoReply>(Timer.set, Timer.clear, () => packetHandler.drainBuffered())
    this.#offset = 0
    this.#awaitWriteResponse = awaitWriteResponse
    this.#onCommandRead = (values) => {
      this.#waitSlot.resolve(values)
    }
    this.#txBuf = new Uint8Array(64)
    const serial = serialOverride ?? config.serial ?? {}
    const port = serial.port ?? 2
    const receive = serial.receive ?? 16
    const transmit = serial.transmit ?? 17
    const baud = serial.baud ?? 1_000_000
    const serialKey = `${port}:${transmit}:${receive}:${baud}:${guardedReads}`
    if (packetHandler == null) {
      trace(`[scservo] serial port=${port} tx=${transmit} rx=${receive} baud=${baud}\n`)
      packetHandler = new PacketHandler({
        receive,
        transmit,
        baud,
        port,
      })
      packetHandlerSerialKey = serialKey
    } else if (packetHandlerSerialKey !== serialKey) {
      throw new Error(
        `SCServo PacketHandler serial config mismatch: existing=${packetHandlerSerialKey}, requested=${serialKey}`,
      )
    }
    if (packetHandler.hasCallbackOf(id)) {
      throw new Error('This id is already instantiated')
    }
    packetHandler.registerCallback(this.#id, this.#onCommandRead)
  }
  teardown(): void {
    packetHandler.removeCallback(this.#id)
  }
  get id(): number {
    return this.#id
  }

  #dispatchCommand(
    id: number,
    command: Command,
    address: Address,
    onResult: CommandCallback,
    onError: ErrorCallback,
    timeoutMs: number,
    ...values: number[]
  ): boolean {
    const waitsForResponse = command === COMMAND.READ || this.#awaitWriteResponse
    if (this.#isWriting || (waitsForResponse && this.#waitSlot.isWaiting)) {
      onError(new Error(COMMAND_BUSY_ERROR))
      return false
    }
    if (waitsForResponse && !packetHandler.expectReply(id, command === COMMAND.READ ? values[0] : 0)) {
      onError(new Error(COMMAND_BUSY_ERROR))
      return false
    }
    this.#isWriting = true
    this.#txBuf[0] = 0xff
    this.#txBuf[1] = 0xff
    this.#txBuf[2] = id
    this.#txBuf[3] = values.length + 3
    this.#txBuf[4] = command // write or read
    this.#txBuf[5] = address
    let idx = 6
    for (const v of values) {
      this.#txBuf[idx] = v
      idx++
    }
    this.#txBuf[idx] = checksum(this.#txBuf, idx)
    idx++
    // trace(`writing: ${this.#txBuf.subarray(0, idx)}\n`)
    if (waitsForResponse) packetHandler.sent(this.#txBuf.subarray(0, idx))
    this.#writePacket(
      idx,
      () => {
        this.#isWriting = false
        if (!waitsForResponse) {
          deferNoResponseResult(onResult)
          return
        }
        const waiting = this.#waitSlot.wait(
          timeoutMs,
          (reply) => (reply instanceof Error ? onError(reply) : onResult(reply)),
          () => {
            packetHandler.resetReply(id)
            trace(`[scservo] timeout id=${id} command=${command} address=${address}\n`)
            onError(new CommandTimeoutError('scservo', timeoutMs))
          },
        )
        if (!waiting) {
          onError(new Error(COMMAND_BUSY_ERROR))
        }
      },
      (error) => {
        packetHandler.resetReply(id)
        this.#isWriting = false
        onError(error)
      },
    )
    return true
  }

  #writePacket(length: number, onWritten: () => void, onError: ErrorCallback, attempt = 0): void {
    const originalFormat = packetHandler.format
    let written = false
    packetHandler.format = 'buffer'
    try {
      packetHandler.write(this.#txBuf.subarray(0, length))
      written = true
    } catch (error) {
      if (attempt >= 1) {
        onError(error)
      } else {
        Timer.set(() => this.#writePacket(length, onWritten, onError, attempt + 1), 1)
      }
    } finally {
      packetHandler.format = originalFormat
    }
    if (!written) {
      return
    }
    onWritten()
  }

  #sendCommand(
    command: Command,
    address: Address,
    onResult: CommandCallback,
    onError: ErrorCallback,
    ...values: number[]
  ): boolean {
    const id = this.#id
    bus.enqueue((release) =>
      this.#dispatchCommand(
        id,
        command,
        address,
        (value) => {
          release()
          onResult(value)
        },
        (error) => {
          release(error instanceof CommandTimeoutError ? COMMAND_RECOVERY_DELAY_MS : 0)
          onError(error)
        },
        COMMAND_TIMEOUT_MS,
        ...values,
      ),
    )
    return true
  }

  #lock(callback?: CompletionCallback): void {
    this.#sendCommand(COMMAND.WRITE, ADDRESS.LOCK, () => callback?.(), callback ?? (() => {}), 1)
  }

  #unlock(callback?: CompletionCallback): void {
    this.#sendCommand(COMMAND.WRITE, ADDRESS.LOCK, () => callback?.(), callback ?? (() => {}), 0)
  }

  /**
   * reads offset angle
   * @note SCS series does not have zero position calibration function.
   *  The offset value should be handled by the application.
   */
  readOffsetAngle(callback: ResultCallback<number>): void {
    this.#sendCommand(
      COMMAND.READ,
      ADDRESS.OFFSET,
      (values) => {
        if (values == null || values.length < 2) {
          callback({
            success: false,
            reason: 'response corrupted',
          })
          return
        }
        const raw = el(values[0], values[1])
        const isCcw = (raw & 0x8000) !== 0
        let offset = raw & 0x7fff
        if (isCcw) {
          offset *= -1
        }
        callback({
          success: true,
          value: offset,
        })
      },
      (error) => callback(failureFromError(error)),
      2,
    )
  }

  /**
   * sets offset angle
   * @param angle offset angle (-2000 to 2000)
   */
  setOffsetAngle(angle: number, callback?: CompletionCallback): void {
    this.#offset = angle
    const isCcw = angle < 0
    const a = isCcw ? angle * -1 : angle
    const value = (Number(isCcw) << 15) | (a & 0x7fff)
    this.#sendCommand(COMMAND.WRITE, ADDRESS.OFFSET, () => callback?.(), callback ?? (() => {}), ...le(value))
  }

  /**
   * load settings from the servo
   */
  loadSettings(callback?: CompletionCallback): void {
    // Offset angle
    this.readOffsetAngle((result) => {
      if (result.success === false) {
        callback?.(result.reason ?? 'failed to read offset angle')
        return
      }
      this.#offset = result.value

      // Further configuration to be loaded below
      callback?.()
    })
  }

  /**
   * save settings to the servo
   */
  saveSettings(callback?: CompletionCallback): void {
    // Offset angle
    this.#unlock((unlockError) => {
      if (unlockError != null) {
        callback?.(unlockError)
        return
      }
      this.setOffsetAngle(this.#offset, (offsetError) => {
        if (offsetError != null) {
          callback?.(offsetError)
          return
        }
        this.#lock(callback)
      })
    })
  }

  flashId(id: number, callback?: CompletionCallback): void {
    if (packetHandler.hasCallbackOf(id)) {
      callback?.(new Error(`id(${id}) is already used\n`))
      return
    }
    // trace('unlocking\n')
    this.#unlock((unlockError) => {
      if (unlockError != null) {
        callback?.(unlockError)
        return
      }
      // trace('setting new id\n')
      const oldId = this.#id
      if (
        !this.#sendCommand(
          COMMAND.WRITE,
          ADDRESS.ID,
          () => {
            this.#lock((lockError) => {
              if (lockError != null) {
                callback?.(lockError)
                return
              }
              packetHandler.removeCallback(oldId)
              callback?.()
            })
          },
          callback ?? (() => {}),
          id,
        )
      ) {
        return
      }
      this.#id = id
      packetHandler.registerCallback(this.#id, this.#onCommandRead)
      // trace(`now we use new id(${id}\n`)
    })
  }

  /**
   * sets angle immediately
   * @param angle angle(degree)
   * @returns TBD
   */
  setAngle(angle: number, callback?: CompletionCallback): void {
    const a = Math.floor(clamp(((angle + this.#offset) * 1024) / 200, 0, 0x03ff))
    this.setRawPosition(a, callback)
  }

  /**
   * sets angle within goal time
   * @param angle angle(degree)
   * @param goalTimeMilliseconds time in milliseconds
   * @returns TBD
   */
  setAngleInTime(
    angle: number,
    goalTimeMilliseconds: SCServoGoalTimeMilliseconds,
    callback?: CompletionCallback,
  ): void {
    // 0 <= a <= 1023
    const a = Math.floor(clamp(((angle + this.#offset) * 1024) / 200, 0, 0x03ff))
    this.setRawPositionInTime(a, goalTimeMilliseconds, callback)
  }

  #readRegister(
    address: Address,
    length: number,
    done: (values: Uint8Array, issuedAt: number) => void,
    fail: ErrorCallback,
    initialDelay = 2,
  ): void {
    const started = Time.ticks
    let issuedAt = started
    let issued = 0
    guardedServoRead({
      controlReadback: address !== ADDRESS.PRESENT_POSITION && address !== ADDRESS.PRESENT_SPEED,
      initialDelay,
      elapsed: () => Time.delta(started, Time.ticks),
      schedule: (fn, delay) => Timer.set(fn, delay),
      request: (timeout, success, failure) => {
        const release = bus.acquire()
        if (!release) {
          failure(new Error(COMMAND_BUSY_ERROR))
          return
        }
        if (!issued) issuedAt = Time.ticks
        issued++
        this.#dispatchCommand(
          this.#id,
          COMMAND.READ,
          address,
          (value) => {
            release()
            if (value?.length === length) success(value)
            else failure(new Error('Invalid servo reply length'))
          },
          (error) => {
            release(error instanceof CommandTimeoutError ? servoReadRecoveryMs : 0)
            failure(error)
          },
          timeout,
          length,
        )
      },
      retryable: (error) => error instanceof CommandTimeoutError,
      done: (value, attempts) => {
        if (attempts > 1) trace(`[scservo] recovered read id=${this.#id} address=${address} attempts=${attempts}\n`)
        done(value, issuedAt)
      },
      fail: (error) => {
        trace(
          `[scservo] read failed id=${this.#id} address=${address} issued=${issued} elapsedMs=${Time.delta(started, Time.ticks)} cause=${error instanceof Error ? error.message : String(error)}\n`,
        )
        fail(error)
      },
    })
  }

  static #writePair(
    pan: SCServo,
    tilt: SCServo,
    address: number,
    panValues: number[],
    tiltValues: number[],
    callback?: CompletionCallback,
  ): void {
    const release = bus.acquire()
    if (!release) {
      callback?.(new Error(COMMAND_BUSY_ERROR))
      return
    }
    const parameters = [pan.id, ...panValues]
    if (tiltValues.length) parameters.push(tilt.id, ...tiltValues)
    const bytes = Uint8Array.of(
      255,
      255,
      BROADCAST_ID,
      4 + parameters.length,
      0x83,
      address,
      panValues.length,
      ...parameters,
      0,
    )
    bytes[bytes.length - 1] = checksum(bytes, bytes.length - 1)
    const format = packetHandler.format
    try {
      packetHandler.format = 'buffer'
      packetHandler.write(bytes)
    } catch (error) {
      release()
      callback?.(error)
      return
    } finally {
      packetHandler.format = format
    }
    Timer.set(() => {
      release()
      callback?.()
    }, 1)
  }

  static withBusIdle(operation: () => Promise<void>): Promise<void> {
    return new Promise((resolve, reject) =>
      bus.enqueue((release) => {
        operation()
          .finally(() => release())
          .then(resolve, reject)
      }),
    )
  }

  readYawRegister(address: number, length: number): Promise<number[]> {
    return new Promise((resolve, reject) =>
      this.#readRegister(address as Address, length, (v) => resolve(Array.from(v)), reject),
    )
  }
  writeYawRegister(address: number, values: number[]): Promise<void> {
    return new Promise((resolve, reject) =>
      SCServo.#writePair(this, this, address, values, [], (error) => {
        if (error) reject(error)
        else {
          trace(`[scservo] yaw issued id=${this.id} address=${address} data=${values}\n`)
          resolve()
        }
      }),
    )
  }

  static setPairPosition(
    pan: SCServo,
    tilt: SCServo,
    yaw: number | undefined,
    pitch: number,
    ms: number,
    callback?: CompletionCallback,
  ): void {
    const fields = (position: number) => (ms > 0 ? [...le(position), ...le(ms)] : le(position))
    if (yaw === undefined) SCServo.#writePair(tilt, tilt, ADDRESS.GOAL_POSITION, fields(pitch), [], callback)
    else SCServo.#writePair(pan, tilt, ADDRESS.GOAL_POSITION, fields(yaw), fields(pitch), callback)
  }

  static setPairTorque(
    pan: SCServo,
    tilt: SCServo,
    yawEnabled: boolean,
    pitchEnabled: boolean,
    callback?: CompletionCallback,
  ): void {
    const apply = (recover: boolean) =>
      SCServo.#writePair(pan, tilt, ADDRESS.TORQUE_ENABLE, [Number(yawEnabled)], [Number(pitchEnabled)], (err) => {
        if (err) return callback?.(err)
        const check = (servo: SCServo, enabled: boolean, done: CompletionCallback) =>
          servo.#readRegister(
            ADDRESS.TORQUE_ENABLE,
            1,
            (values) => {
              trace(`[scservo] torque readback expected=${Number(enabled)} id=${servo.id} raw=${values?.[0]}\n`)
              done(
                values?.length === 1 && values[0] === Number(enabled)
                  ? undefined
                  : new Error('Torque setting unconfirmed'),
              )
            },
            done,
            enabled && servo === pan ? 18 : 2,
          )
        check(pan, yawEnabled, (panError) =>
          check(tilt, pitchEnabled, (tiltError) => {
            const error = panError ?? tiltError
            if (error && recover) {
              trace('[scservo] torque OFF unconfirmed; retrying OFF and both readbacks\n')
              apply(false)
            } else callback?.(error)
          }),
        )
      })
    apply(!yawEnabled && !pitchEnabled)
  }

  setRawPosition(rawPosition: number, callback?: CompletionCallback): void {
    const position = Math.floor(clamp(rawPosition, 0, 0x03ff))
    this.#sendCommand(COMMAND.WRITE, ADDRESS.GOAL_POSITION, () => callback?.(), callback ?? (() => {}), ...le(position))
  }

  setRawPositionInTime(
    rawPosition: number,
    goalTimeMilliseconds: SCServoGoalTimeMilliseconds,
    callback?: CompletionCallback,
  ): void {
    const position = Math.floor(clamp(rawPosition, 0, 0x03ff))
    this.#sendCommand(
      COMMAND.WRITE,
      ADDRESS.GOAL_POSITION,
      () => callback?.(),
      callback ?? (() => {}),
      ...le(position),
      ...le(goalTimeMilliseconds),
    )
  }

  readRawPosition(callback: ResultCallback<{ position: number; issuedAt?: number }>): void {
    if (this.#guarded) {
      this.#readRegister(
        ADDRESS.PRESENT_POSITION,
        2,
        (values, issuedAt) => callback({ success: true, value: { position: el(values[0], values[1]), issuedAt } }),
        (error) => callback(failureFromError(error)),
      )
      return
    }
    this.#sendCommand(
      COMMAND.READ,
      ADDRESS.PRESENT_POSITION,
      (values) => {
        if (values == null || values.length < 2) {
          callback({
            success: false,
            reason: 'response corrupted.',
          })
          return
        }
        callback({
          success: true,
          value: { position: el(values[0], values[1]) },
        })
      },
      (error) => callback(failureFromError(error)),
      2,
    )
  }

  /**
   * sets torque
   * @param enable enable
   * @returns TBD
   */
  setTorque(enable: boolean, callback?: CompletionCallback): void {
    this.#sendCommand(COMMAND.WRITE, ADDRESS.TORQUE_ENABLE, () => callback?.(), callback ?? (() => {}), Number(enable))
  }

  /**
   * reads servo's present status
   * @returns angle(degree)
   */
  readStatus(callback: ResultCallback<{ angle: number }>): void {
    this.readRawPosition((raw) => {
      if (raw.success === false) {
        callback({
          success: false,
          reason: raw.reason,
        })
        return
      }
      const angle = (raw.value.position * 200) / 1024 - this.#offset
      callback({
        success: true,
        value: { angle },
      })
    })
  }
}

export default SCServo
