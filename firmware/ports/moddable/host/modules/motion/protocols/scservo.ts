import Serial from 'embedded:io/serial'
import config from 'mc/config'

import { CommandTimeoutError } from 'servo-command-error'
import SingleWaitSlot from 'single-wait-slot'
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

// biome-ignore lint/correctness/noUnusedVariables: constant for future use
const BROADCAST_ID = 0xfe // 254
const MAX_ID = 0xfc // 252
// biome-ignore lint/correctness/noUnusedVariables: constant for future use
const SCS_END = 0

const COMMAND = {
  WRITE: 0x03,
  READ: 0x02,
} as const
type Command = (typeof COMMAND)[keyof typeof COMMAND]

const ADDRESS = {
  ID: 5,
  OFFSET: 31,
  TORQUE_ENABLE: 40,
  GOAL_ACC: 41,
  GOAL_POSITION: 42,
  GOAL_TIME: 44,
  LOCK: 48,
  PRESENT_POSITION: 56,
} as const
type Address = (typeof ADDRESS)[keyof typeof ADDRESS]

const RX_STATE = {
  SEEK: 0,
  HEAD: 1,
  BODY: 2,
} as const
type RxState = (typeof RX_STATE)[keyof typeof RX_STATE]

function assertNeverRxState(state: never): never {
  throw new Error(`Unknown RX state: ${state}`)
}

export type PositionExchange = {
  (id: number, raw: number, durationMs: number): number
  start(steps: ArrayBuffer): number
  finish(): number
  cancel(): number
}

function checkExchange(status: number): void {
  if (status === -1) throw new CommandTimeoutError('scservo', 3)
  if (status !== 0) throw new Error(`scservo status ${status}`)
}

type ReceiveFrame = (frame: Uint8Array) => void
const emptyPayload = new Uint8Array(0)
type ServoReply = { status: number; payload: Uint8Array }

class PacketHandler extends Serial {
  #callbacks: Map<number, ReceiveFrame>
  #fifo = new Uint8Array(256)
  #rxBuffer: Uint8Array
  #idx: number
  #state: RxState
  #count: number
  #queue: (() => void)[] = []
  #busy = false
  #draining = false
  #polling = false
  #reserved = false
  #recovering = false
  #readAvailable: (count: number, buffered?: Uint8Array) => void
  constructor(option) {
    const onReadable = function (this: PacketHandler, byte: number, buffered?: Uint8Array) {
      if (this.#reserved) return
      const rxBuf = this.#rxBuffer
      for (let b = 0; b < byte; b++) {
        const value = buffered ? buffered[b] : (this.read() as number | undefined)
        if (value === undefined) break
        if (this.#recovering) continue
        // NOTE: We can safely read a number
        rxBuf[this.#idx++] = value
        switch (this.#state) {
          case RX_STATE.SEEK:
            if (this.#idx >= 2) {
              // see header
              if (rxBuf[0] === 0xff && rxBuf[1] === 0xff) {
                // packet found
                this.#state = RX_STATE.HEAD
              } else {
                // reset seek
                // trace('seeking failed. reset\n')
                this.#idx = value === 0xff ? 1 : 0
                rxBuf[0] = value
              }
            }
            break
          case RX_STATE.HEAD:
            if (this.#idx === 3 && value === 0xff) {
              this.#idx = 2
              break
            }
            if (this.#idx >= 4) {
              this.#count = rxBuf[3]
              if (this.#count < 2 || this.#count > rxBuf.length - 4) {
                this.resetReceiver()
              } else {
                this.#state = RX_STATE.BODY
              }
            }
            break
          case RX_STATE.BODY:
            this.#count -= 1
            if (this.#count === 0) {
              // trace('received packet!\n')
              const cs = checksum(rxBuf, this.#idx - 1) & 0xff
              const id = rxBuf[2]
              const packetLength = this.#idx
              this.resetReceiver()
              if (cs === rxBuf[packetLength - 1] && this.#callbacks.has(id)) {
                this.#callbacks.get(id)(rxBuf.subarray(0, packetLength))
              } else {
                trace(`unknown packet for ${id} ... ${rxBuf.subarray(0, packetLength)}. ignoring\n`)
              }
            }
            break
          default: {
            assertNeverRxState(this.#state)
          }
        }
        // noop
      }
    }
    super({
      ...option,
      format: 'number',
      onReadable,
    })
    this.#readAvailable = onReadable.bind(this)
    this.#callbacks = new Map<number, ReceiveFrame>()
    this.#rxBuffer = new Uint8Array(64)
    this.#idx = 0
    this.#state = RX_STATE.SEEK
  }
  poll(): boolean {
    if (this.#reserved) return false
    // Drain the UART FIFO before timing out. The XS timer can run before
    // an already posted Serial.onReadable callback under UI/audio load.
    let count: number | undefined
    this.format = 'buffer'
    try {
      count = this.read(this.#fifo)
    } finally {
      this.format = 'number'
    }
    if (count && !this.#recovering) {
      // A synchronous release must not expose the next waiter to the tail of
      // this buffer or to the timeout that initiated this poll.
      this.#polling = true
      try {
        this.#readAvailable(count, this.#fifo)
        return this.#busy
      } finally {
        this.#polling = false
        if (!this.#busy) this.#drain()
      }
    }
    return true
  }

  hasCallbackOf(id: number): boolean {
    return this.#callbacks.has(id)
  }
  registerCallback(id: number, callback: ReceiveFrame) {
    this.#callbacks.set(id, callback)
  }
  removeCallback(id: number, owner: ReceiveFrame) {
    if (this.#callbacks.get(id) === owner) this.#callbacks.delete(id)
  }

  resetReceiver(): void {
    this.#idx = 0
    this.#state = RX_STATE.SEEK
    this.#count = 0
  }

  get canReserve(): boolean {
    return !this.#busy
  }

  reserve(): void {
    if (this.#busy) throw new Error(COMMAND_BUSY_ERROR)
    this.#prepare()
    this.#reserved = true
  }

  enqueue(dispatch: () => void, continuation = false): void {
    // Finish an EEPROM ID transaction before dispatching queued poses or torque.
    if (continuation) this.#queue.unshift(dispatch)
    else this.#queue.push(dispatch)
    this.#drain()
  }

  // Keep the bus reserved before invoking user callbacks, including callbacks
  // which synchronously enqueue a command for a different servo.
  release<T>(recover: boolean, notify: ((value: T) => void) | undefined, value: T): void {
    if (this.#reserved && !recover && !this.#queue.length) {
      this.#reserved = false
      this.#busy = false
      notify?.(value)
      return
    }
    this.#reserved = false
    this.#recovering = recover
    this.resetReceiver()
    const resume = () => {
      this.resetReceiver()
      this.#recovering = false
      this.#busy = false
      this.#drain()
    }
    try {
      Timer.set(resume, recover ? COMMAND_RECOVERY_DELAY_MS : 0)
    } catch {
      // Keep the bus busy through notification even without a release timer.
      // Include the partial first tick on the ESP32's 1 kHz scheduler.
      if (recover) Timer.delay(COMMAND_RECOVERY_DELAY_MS + 1)
      try {
        notify?.(value)
      } finally {
        resume()
      }
      return
    }
    notify?.(value)
  }

  #drain(): void {
    if (this.#busy || this.#draining || this.#polling) return
    this.#draining = true
    try {
      // A failed release timer can make a write complete synchronously.
      // Run its successors in this loop, never on a nested dispatch stack.
      while (!this.#busy) {
        const dispatch = this.#queue.shift()
        if (!dispatch) break
        this.#prepare()
        dispatch()
      }
    } finally {
      this.#draining = false
    }
  }

  #prepare(): void {
    this.#busy = true
    // Idle/startup noise and delayed replies belong to the previous transaction.
    // Discard them before installing a new command's response waiter.
    this.#recovering = true
    this.poll()
    this.resetReceiver()
    this.#recovering = false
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
  serial?: Partial<{
    receive: number
    transmit: number
    baud: number
    port: number
  }>
}
type CommandCallback = (values: Uint8Array | undefined) => void
type ErrorCallback = (error: unknown) => void
type DispatchErrorCallback = (error: unknown, unacknowledged?: boolean) => void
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

function deferNoResponseResult(onResult: CommandCallback, onError: ErrorCallback): void {
  // The M5StackChan driver chains pan/tilt writes. Keep no-response writes off the
  // current Serial.onReadable stack so nested callbacks cannot exhaust the XS stack.
  Timer.set(() => {
    try {
      onResult(undefined)
    } catch (error) {
      onError(error)
    }
  }, 0)
}

let packetHandler: PacketHandler = null
let packetHandlerSerialKey: string | null = null
class SCServo {
  #id: number
  #pendingId?: number
  #closed = false
  #onCommandRead: ReceiveFrame
  #txBuf: Uint8Array
  #waitSlot: SingleWaitSlot<ServoReply>
  #responseLength = 0
  #offset: number
  #awaitWriteResponse: boolean
  #isWriting = false
  constructor({ id, awaitWriteResponse = true, serial: serialOverride }: SCServoConstructorParam) {
    this.#id = id
    this.#waitSlot = new SingleWaitSlot<ServoReply>(
      (callback, timeout) =>
        Timer.set(() => {
          if (packetHandler.poll() && this.#waitSlot.isWaiting) callback()
        }, timeout),
      Timer.clear,
    )
    this.#offset = 0
    this.#awaitWriteResponse = awaitWriteResponse
    this.#onCommandRead = (frame) => {
      if (!this.#waitSlot.isWaiting) return
      const tx = this.#txBuf
      const writingId = tx[4] === COMMAND.WRITE && tx[5] === ADDRESS.ID
      if (frame[2] !== tx[2] && !(writingId && frame[2] === tx[6])) return
      if (frame.length === this.#txBuf[3] + 4 && frame.every((byte, index) => byte === this.#txBuf[index])) return
      const status = frame[4]
      const payloadLength = frame.length - 6
      if (payloadLength !== this.#responseLength) return
      this.#waitSlot.resolve({ status, payload: payloadLength ? frame.slice(5, -1) : emptyPayload })
    }
    this.#txBuf = new Uint8Array(64)
    const serial = serialOverride ?? config.serial ?? {}
    const port = serial.port ?? 2
    const receive = serial.receive ?? 16
    const transmit = serial.transmit ?? 17
    const baud = serial.baud ?? 1_000_000
    const serialKey = `${port}:${transmit}:${receive}:${baud}`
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
    this.#closed = true
    // Keep both addresses reserved through the final EEPROM lock response.
    if (this.#pendingId === undefined) packetHandler.removeCallback(this.#id, this.#onCommandRead)
  }
  get id(): number {
    return this.#id
  }

  #dispatchCommand(
    id: number,
    command: Command,
    address: Address,
    onResult: CommandCallback,
    onError: DispatchErrorCallback,
    ...values: number[]
  ): boolean {
    const waitsForResponse = command === COMMAND.READ || this.#awaitWriteResponse
    if (this.#isWriting || (waitsForResponse && this.#waitSlot.isWaiting)) {
      onError(new Error(COMMAND_BUSY_ERROR))
      return false
    }
    this.#isWriting = true
    this.#responseLength = command === COMMAND.READ ? values[0] : 0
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
    this.#writePacket(
      idx,
      () => {
        this.#isWriting = false
        if (!waitsForResponse) {
          deferNoResponseResult(onResult, onError)
          return
        }
        const waiting = this.#waitSlot.wait(
          COMMAND_TIMEOUT_MS,
          ({ status, payload }) => {
            if (status === 0) onResult(payload)
            else onError(new Error(`scservo status ${status} id=${id} command=${command} address=${address}`))
          },
          () => {
            trace(`[scservo] timeout id=${id} command=${command} address=${address}\n`)
            onError(new CommandTimeoutError('scservo', COMMAND_TIMEOUT_MS))
          },
        )
        if (!waiting) {
          onError(new Error(COMMAND_BUSY_ERROR))
        } else if (command === COMMAND.WRITE && address === ADDRESS.GOAL_POSITION) {
          // Audio can delay onReadable after the ACK is already in the UART FIFO.
          try {
            Timer.set(() => {
              if (this.#waitSlot.isWaiting) packetHandler.poll()
            }, 0)
          } catch {
            // Optional poll only. onReadable and the ACK timeout still own this write.
          }
        }
      },
      (error, unacknowledged) => {
        this.#isWriting = false
        onError(error, unacknowledged)
      },
    )
    return true
  }

  #writePacket(length: number, onWritten: () => void, onError: DispatchErrorCallback, attempt = 0): void {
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
        try {
          Timer.set(() => this.#writePacket(length, onWritten, onError, attempt + 1), 1)
        } catch (timerError) {
          onError(timerError)
        }
      }
    } finally {
      packetHandler.format = originalFormat
    }
    if (!written) {
      return
    }
    try {
      onWritten()
    } catch (error) {
      // Bytes were transmitted, but no waiter could be installed. Quarantine
      // their ACK before another command can use the bus.
      onError(error, true)
    }
  }

  #sendCommand(
    command: Command,
    address: Address,
    onResult: CommandCallback,
    onError: ErrorCallback,
    ...values: number[]
  ): boolean {
    this.#enqueueCommand(command, address, onResult, onError, values)
    return true
  }

  #enqueueCommand(
    command: Command,
    address: Address,
    onResult: CommandCallback,
    onError: DispatchErrorCallback,
    values: number[],
    continuationId?: number,
  ): void {
    packetHandler.enqueue(() => {
      if (this.#closed && continuationId === undefined) {
        packetHandler.release(false, onError, new Error('SCServo is closed'))
        return
      }
      let settled = false
      const finish = (error?: unknown, result?: Uint8Array, unacknowledged = false) => {
        if (settled) return
        settled = true
        if (error === undefined) packetHandler.release(false, onResult, result)
        else if (unacknowledged || error instanceof CommandTimeoutError)
          packetHandler.release(true, (cause) => onError(cause, true), error)
        else packetHandler.release(false, onError, error)
      }
      try {
        this.#dispatchCommand(
          continuationId ?? this.#id,
          command,
          address,
          (result) => finish(undefined, result),
          (error, unacknowledged) => finish(error, undefined, unacknowledged),
          ...values,
        )
      } catch (error) {
        if (settled) throw error
        finish(error)
      }
    }, continuationId !== undefined)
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
    if (!Number.isInteger(id) || id < 0 || id > MAX_ID) {
      callback?.(new RangeError(`invalid servo ID: ${id}`))
      return
    }
    if (packetHandler.hasCallbackOf(id)) {
      callback?.(new Error(`id(${id}) is already used\n`))
      return
    }
    if (this.#closed || this.#pendingId !== undefined) {
      callback?.(new Error(COMMAND_BUSY_ERROR))
      return
    }
    const oldId = this.#id
    this.#pendingId = id
    packetHandler.registerCallback(id, this.#onCommandRead)
    const finish = (error?: unknown) => {
      packetHandler.removeCallback(this.#id === id ? oldId : id, this.#onCommandRead)
      if (this.#closed) packetHandler.removeCallback(this.#id, this.#onCommandRead)
      this.#pendingId = undefined
      callback?.(error)
    }
    const lock = (actual: number, failure?: unknown) => {
      this.#id = actual
      this.#enqueueCommand(COMMAND.WRITE, ADDRESS.LOCK, () => finish(failure), finish, [1], actual)
    }
    const recover = (failure: unknown) => {
      // A lost write ACK does not tell us which address is active. Read back
      // the ID register instead of repeating the EEPROM write.
      const probe = (candidate: number) => {
        const missing = () => {
          if (candidate === id) probe(oldId)
          else finish(new Error(`scservo ID unconfirmed after change ${oldId} -> ${id}: ${failure}`))
        }
        this.#enqueueCommand(
          COMMAND.READ,
          ADDRESS.ID,
          (bytes) => {
            if (bytes?.[0] !== candidate) missing()
            else lock(candidate, candidate === id ? undefined : failure)
          },
          missing,
          [1],
          candidate,
        )
      }
      probe(id)
    }
    this.#enqueueCommand(
      COMMAND.WRITE,
      ADDRESS.LOCK,
      () => {
        this.#enqueueCommand(
          COMMAND.WRITE,
          ADDRESS.ID,
          () => {
            if (this.#awaitWriteResponse) lock(id)
            else recover(new Error('ID change not confirmed'))
          },
          (error, unacknowledged) => {
            if (unacknowledged) recover(error)
            else lock(oldId, error)
          },
          [id],
          oldId,
        )
      },
      (error, unacknowledged) => {
        if (unacknowledged) lock(oldId, error)
        else finish(error)
      },
      [0],
    )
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

  setRawPosition(rawPosition: number, callback?: CompletionCallback): void {
    const position = Math.floor(clamp(rawPosition, 0, 0x03ff))
    this.#sendCommand(COMMAND.WRITE, ADDRESS.GOAL_POSITION, () => callback?.(), callback ?? (() => {}), ...le(position))
  }

  get canPlaySequence(): boolean {
    return packetHandler.canReserve
  }

  playSequence(
    exchange: PositionExchange,
    steps: Uint16Array,
    durationMs: number,
    done: CompletionCallback,
  ): () => void {
    packetHandler.reserve()
    let timer: ReturnType<typeof Timer.set> | undefined
    const complete = (cancel: boolean) => {
      if (timer === undefined) return
      if (cancel) Timer.clear(timer)
      timer = undefined
      let failure: unknown
      try {
        checkExchange(cancel ? exchange.cancel() : exchange.finish())
      } catch (error) {
        failure = error
      }
      packetHandler.release(failure != null, done, failure)
    }
    try {
      timer = Timer.set(() => complete(false), durationMs)
      checkExchange(exchange.start(steps.buffer as ArrayBuffer))
    } catch (error) {
      // start() may have written one or both axes before reporting a lost ACK.
      const attemptedWrite = timer !== undefined
      if (timer !== undefined) Timer.clear(timer)
      timer = undefined
      packetHandler.release(attemptedWrite, undefined, undefined)
      throw error
    }
    return () => complete(true)
  }

  moveAxes(
    exchange: PositionExchange,
    pan: number,
    tilt: SCServo,
    pitch: number,
    durationMs: number,
    done?: CompletionCallback,
  ): void {
    packetHandler.enqueue(() => {
      let failure: unknown
      try {
        this.#writeTimedPosition(exchange, pan, durationMs)
        tilt.#writeTimedPosition(exchange, pitch, durationMs)
      } catch (error) {
        failure = error
      }
      packetHandler.release(failure != null, done, failure)
    })
  }

  #writeTimedPosition(exchange: PositionExchange, raw: number, durationMs: number): void {
    checkExchange(exchange(this.#id, raw, durationMs))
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

  readRawPosition(callback: ResultCallback<{ position: number }>): void {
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
