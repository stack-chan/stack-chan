import startUsbAudioBridge, {
  type UsbAudioBridgeControl,
  type UsbAudioMicrophoneInputFactory,
  type UsbAudioSpeakerOutput,
  type UsbAudioSpeakerOutputFactory,
} from 'stackchan-usb-audio-core'
import {
  crc32,
  decodeStackChanFrame,
  encodeStackChanFrame,
  STACKCHAN_CAPABILITIES,
  STACKCHAN_MAX_PAYLOAD_BYTES,
  StackChanCapability,
  StackChanControl,
  StackChanFrameType,
  StackChanStatus,
} from 'stackchan-usb-protocol'
import { type USBSerialIO, type USBSerialOptions, USBSerialOutputFullError } from 'stackchan-usb-serial-types'
import { assert, equal } from 'testing/assert'
import TextDecoder from 'text/decoder'
import Time from 'time'

class FakeUSBSerial implements USBSerialIO {
  connected = true
  format: 'buffer' = 'buffer'
  readonly writes: Uint8Array[] = []
  writeAttempts = 0
  outputFull = false
  closed = false
  #options: USBSerialOptions
  #incoming = new Uint8Array(0)

  constructor(options: USBSerialOptions) {
    this.#options = options
  }

  enqueue(bytes: Uint8Array): void {
    const combined = new Uint8Array(this.#incoming.byteLength + bytes.byteLength)
    combined.set(this.#incoming)
    combined.set(bytes, this.#incoming.byteLength)
    this.#incoming = combined
  }

  notifyReadable(): void {
    this.#options.onReadable?.call(this, this.#incoming.byteLength)
  }

  notifyWritable(): void {
    this.#options.onWritable?.call(this)
  }

  notifyError(): void {
    this.#options.onError?.call(this)
  }

  read(): ArrayBuffer | undefined
  read(maximumBytes: number): ArrayBuffer | undefined
  read(target: Uint8Array): number | undefined
  read(target?: number | Uint8Array): ArrayBuffer | number | undefined {
    if (this.closed) throw new Error('closed')
    if (this.#incoming.byteLength === 0) return
    const maximum =
      target instanceof Uint8Array ? target.byteLength : typeof target === 'number' ? target : this.#incoming.byteLength
    const count = Math.min(maximum, this.#incoming.byteLength)
    const bytes = this.#incoming.slice(0, count)
    this.#incoming = this.#incoming.slice(count)
    if (target instanceof Uint8Array) {
      target.set(bytes)
      return count
    }
    return bytes.buffer
  }

  write(source: Uint8Array): void {
    if (this.closed) throw new Error('closed')
    this.writeAttempts += 1
    if (this.outputFull) throw new USBSerialOutputFullError()
    this.writes.push(source.slice())
  }

  close(): void {
    this.closed = true
  }
}

const unusedMicrophoneFactory: UsbAudioMicrophoneInputFactory = () => {
  throw new Error('microphone should not be opened')
}
const unusedSpeakerFactory: UsbAudioSpeakerOutputFactory = () => {
  throw new Error('speaker should not be opened')
}

class FakeSpeakerOutput implements UsbAudioSpeakerOutput {
  volume = 1
  readonly bufferedBytes = 0
  readonly physicalWrittenBytes = 0
  readonly physicalWritableBytes = 0
  readonly physicalWritableCallbacks = 0
  readonly physicalMaxWritableGapMilliseconds = 0
  readonly physicalAudioActive = false
  readonly physicalAwaitingDrain = false

  start(): void {}
  poll(): void {}
  write(): void {}
  finish(): void {}
  stop(): void {}
  close(): void {}
}

function hello(capabilities = STACKCHAN_CAPABILITIES): Uint8Array {
  const payload = new Uint8Array(8)
  const view = new DataView(payload.buffer)
  view.setUint32(0, STACKCHAN_MAX_PAYLOAD_BYTES, true)
  view.setUint32(4, capabilities, true)
  return encodeStackChanFrame({
    type: StackChanFrameType.CONTROL,
    flags: StackChanControl.HELLO,
    sequence: 0,
    payload,
  })
}

function status(value: StackChanStatus): Uint8Array {
  return encodeStackChanFrame({
    type: StackChanFrameType.CONTROL,
    flags: StackChanControl.STATUS,
    sequence: 1,
    payload: Uint8Array.of(value),
  })
}

function speakerControl(control: StackChanControl, sequence: number): Uint8Array {
  return encodeStackChanFrame({
    type: StackChanFrameType.CONTROL,
    flags: control,
    streamId: 1,
    sequence,
    sampleRate: 24_000,
    payload: new Uint8Array(0),
  })
}

function speakerPcm(): Uint8Array {
  return encodeStackChanFrame({
    type: StackChanFrameType.SPEAKER_PCM,
    flags: 0,
    streamId: 1,
    sequence: 0,
    sampleRate: 24_000,
    payload: Uint8Array.of(0, 0),
  })
}

function concatenate(...parts: Uint8Array[]): Uint8Array {
  const combined = new Uint8Array(parts.reduce((total, part) => total + part.byteLength, 0))
  let offset = 0
  for (const part of parts) {
    combined.set(part, offset)
    offset += part.byteLength
  }
  return combined
}

function startWithFakeSerial(
  options: {
    headPtt?: boolean
    createMicrophoneInput?: UsbAudioMicrophoneInputFactory
    speakerVolume?: number
    createSpeakerOutput?: UsbAudioSpeakerOutputFactory
  } = {},
): {
  bridge: UsbAudioBridgeControl
  serial: FakeUSBSerial
  transportStates: string[]
} {
  let serial: FakeUSBSerial | undefined
  const bridge = startUsbAudioBridge({
    speakerVolume: options.speakerVolume,
    headPtt: options.headPtt,
    createMicrophoneInput: options.createMicrophoneInput ?? unusedMicrophoneFactory,
    createSpeakerOutput: options.createSpeakerOutput ?? unusedSpeakerFactory,
    createUSBSerial(options) {
      serial = new FakeUSBSerial(options)
      return serial
    },
    checksum: crc32,
  })
  if (!serial) throw new Error('bridge should create USB serial')
  const transportStates: string[] = []
  bridge.setTransportStateHandler((state) => transportStates.push(state))
  return { bridge, serial, transportStates }
}

function testHeadPtt(): void {
  const capabilities = STACKCHAN_CAPABILITIES | StackChanCapability.PTT
  const legacy = startWithFakeSerial()
  legacy.serial.enqueue(hello(capabilities))
  legacy.serial.notifyReadable()
  legacy.bridge.ptt('start', Time.ticks + 1)
  equal(legacy.serial.writes.length, 1, 'PTT must be opt-in')
  legacy.bridge.close()

  let afterRelease: () => void
  let closed = false

  const { bridge, serial } = startWithFakeSerial({
    headPtt: true,
    createMicrophoneInput: (options) => ({
      start() {
        options.onStarted.call(this)
        options.onReadable.call(this, Uint8Array.of(17, 23))
        afterRelease = () => options.onReadable.call(this, new Uint8Array(640))
      },
      close() {
        closed = true
      },
    }),
  })
  let ticks = Time.ticks + 1
  const event = (index: number) => {
    const frame = decodeStackChanFrame(serial.writes[index])
    equal(frame.type, StackChanFrameType.EVENT, 'expected application EVENT')
    return JSON.parse(new TextDecoder().decode(frame.payload))
  }
  for (const mask of [STACKCHAN_CAPABILITIES, capabilities & ~StackChanCapability.EVENT]) {
    serial.enqueue(hello(mask))
    serial.notifyReadable()
    bridge.ptt('start', ++ticks)
    bridge.ptt('finish', ++ticks)
  }
  equal(serial.writes.length, 2, 'without EVENT and PTT only ACKs are sent')
  serial.enqueue(hello(capabilities))
  serial.notifyReadable()
  ticks = Time.ticks + 10
  bridge.ptt('start', ++ticks)
  bridge.ptt('start', ++ticks)
  const first = event(3)
  equal(first.schema, 'stackchan.event.v1', 'PTT schema')
  equal(first.source, 'button', 'PTT source')
  equal(first.type, 'ptt.start', 'press starts one turn')
  assert(/^ptt-[a-f0-9]{8}-1$/.test(first.turnId), 'first turn uses a session nonce')
  const micStart = encodeStackChanFrame({
    type: StackChanFrameType.CONTROL,
    flags: StackChanControl.MIC_START,
    streamId: 3,
    sequence: 1,
    sampleRate: 16000,
    payload: new Uint8Array(0),
  })
  serial.enqueue(micStart)
  serial.notifyReadable()
  serial.outputFull = true
  const release = ++ticks
  bridge.ptt('finish', release)
  bridge.ptt('finish', release)
  assert(closed, 'release stops capture while USB is full')
  for (let i = 0; i < 32; i++) afterRelease()
  serial.enqueue(
    encodeStackChanFrame({
      type: StackChanFrameType.CONTROL,
      flags: StackChanControl.MIC_STOP,
      streamId: 3,
      sequence: 2,
      sampleRate: 16000,
      payload: new Uint8Array(0),
    }),
  )
  serial.notifyReadable()
  serial.outputFull = false
  serial.notifyWritable()
  const tail = decodeStackChanFrame(serial.writes[5])
  equal(tail.type, StackChanFrameType.MICROPHONE_PCM, 'PCM precedes release')
  equal(tail.payload.byteLength, 640, 'fixed PCM frame')
  equal(tail.payload[1], 23, 'last sample survives')
  equal(tail.payload[2], 0, 'padding is silent')
  equal(event(6).type, 'ptt.finish', 'release commits')
  equal(event(6).turnId, first.turnId, 'finish matches start')
  equal(decodeStackChanFrame(serial.writes[7]).flags, StackChanControl.MIC_STOPPED, 'late stop is acknowledged')
  bridge.ptt('start', ++ticks)
  bridge.ptt('finish', release)
  bridge.ptt('cancel', ++ticks)
  bridge.ptt('finish', ++ticks)
  equal(event(8).turnId, `${first.turnId.slice(0, -1)}2`, 'rapid press has a new id')
  equal(event(9).type, 'ptt.cancel', 'slide cancels')
  equal(event(9).turnId, event(8).turnId, 'cancel matches second turn')
  equal(serial.writes.length, 10, 'duplicates and stale releases have no effect')
  bridge.ptt('start', ++ticks)
  serial.enqueue(hello(capabilities))
  serial.notifyReadable()
  bridge.ptt('finish', ++ticks)
  equal(serial.writes.length, 12, 'a new HELLO invalidates a held turn')
  serial.enqueue(micStart)
  serial.notifyReadable()
  ticks = Time.ticks + 20
  bridge.ptt('start', ++ticks)
  bridge.ptt('cancel', release)
  bridge.ptt('finish', ++ticks)
  equal(event(14).type, 'ptt.cancel', 'a turn without its own mic cannot commit unrelated audio')
  bridge.ptt('start', ++ticks)
  serial.notifyError()
  bridge.ptt('finish', ++ticks)
  equal(serial.writes.length, 16, 'disconnect invalidates a held turn')
  bridge.close()
}

function testDetachedMicRetry(): void {
  let starts = 0
  const { bridge, serial } = startWithFakeSerial({
    headPtt: true,
    createMicrophoneInput: (options) => ({
      start() {
        starts++
        options.onStarted.call(this)
      },
      close() {},
    }),
  })
  const request = (streamId: number) => {
    serial.enqueue(
      encodeStackChanFrame({
        type: StackChanFrameType.CONTROL,
        flags: StackChanControl.MIC_START,
        streamId,
        sequence: 1,
        sampleRate: 16000,
        payload: new Uint8Array(0),
      }),
    )
    serial.notifyReadable()
  }
  const capabilities = STACKCHAN_CAPABILITIES | StackChanCapability.PTT
  serial.enqueue(hello(capabilities))
  serial.notifyReadable()
  let ticks = Time.ticks + 1
  bridge.ptt('start', ++ticks)
  serial.outputFull = true
  request(3)
  bridge.ptt('finish', ++ticks)
  request(3)
  serial.outputFull = false
  serial.notifyWritable()
  equal(starts, 1, 'replayed start must not reopen a detached microphone')
  for (const index of [2, 4]) {
    const ack = decodeStackChanFrame(serial.writes[index])
    equal(ack.flags, StackChanControl.MIC_STARTED, 'both requests receive a start ACK')
    equal(ack.streamId, 3, 'ACK identifies the released stream')
  }
  bridge.ptt('start', ++ticks)
  request(4)
  equal(starts, 2, 'a new stream can capture')
  serial.enqueue(hello(capabilities))
  serial.notifyReadable()
  request(3)
  equal(starts, 3, 'HELLO clears detached stream history')
  bridge.close()
}

function testReleaseBeforeMicStarted(): void {
  let lateStart: () => void
  let closed = false
  const { bridge, serial } = startWithFakeSerial({
    headPtt: true,
    createMicrophoneInput: (options) => ({
      start() {
        lateStart = () => {
          options.onStarted.call(this)
          options.onReadable.call(this, new Uint8Array(640))
        }
      },
      close() {
        closed = true
      },
    }),
  })
  serial.enqueue(hello(STACKCHAN_CAPABILITIES | StackChanCapability.PTT))
  serial.notifyReadable()
  let ticks = Time.ticks + 1
  bridge.ptt('start', ++ticks)
  serial.enqueue(
    encodeStackChanFrame({
      type: StackChanFrameType.CONTROL,
      flags: StackChanControl.MIC_START,
      streamId: 5,
      sequence: 1,
      sampleRate: 16000,
      payload: new Uint8Array(0),
    }),
  )
  serial.notifyReadable()
  bridge.ptt('finish', ++ticks)
  assert(closed, 'release closes the starting mic')
  lateStart()
  equal(serial.writes.length, 3, 'late callbacks cannot send MIC_STARTED or audio')
  const event = (index: number) =>
    JSON.parse(new TextDecoder().decode(decodeStackChanFrame(serial.writes[index]).payload))
  equal(event(2).type, 'ptt.cancel', 'release before startup cancels')
  equal(event(2).turnId, event(1).turnId, 'cancel matches the pending turn')
  bridge.close()
}

function testDynamicSpeakerVolume(): void {
  let output: FakeSpeakerOutput | undefined
  const { bridge, serial } = startWithFakeSerial({
    speakerVolume: 0.25,
    createSpeakerOutput: () => {
      output = new FakeSpeakerOutput()
      return output
    },
  })

  bridge.setSpeakerVolume(0.4)
  serial.enqueue(
    concatenate(
      hello(),
      speakerControl(StackChanControl.SPEAKER_START, 1),
      speakerPcm(),
      speakerControl(StackChanControl.SPEAKER_END, 2),
    ),
  )
  serial.notifyReadable()

  assert(output !== undefined, 'speaker end should start playback for buffered PCM')
  equal(output.volume, 0.4, 'playback should use the latest volume set before opening AudioOut')
  bridge.setSpeakerVolume(0.2)
  equal(output.volume, 0.2, 'active playback should receive runtime volume changes')
  bridge.close()
}

function testOutputFullRetry(): void {
  const { bridge, serial, transportStates } = startWithFakeSerial()
  serial.outputFull = true
  serial.enqueue(hello())
  serial.notifyReadable()

  equal(serial.writes.length, 0, 'output-full should retain the complete HELLO_ACK')
  assert(serial.writeAttempts > 0, 'HELLO_ACK should be attempted immediately')
  equal(transportStates[transportStates.length - 1], 'ready', 'HELLO should negotiate EVENT while ACK is queued')

  serial.notifyWritable()
  equal(serial.writes.length, 0, 'a failed writable retry should still retain the frame')

  serial.outputFull = false
  serial.notifyWritable()
  equal(serial.writes.length, 1, 'the retained frame should be written once')
  const response = decodeStackChanFrame(serial.writes[0])
  equal(response.type, StackChanFrameType.CONTROL, 'response should be a control frame')
  equal(response.flags, StackChanControl.HELLO_ACK, 'response should acknowledge HELLO')

  bridge.close()
  const attemptsAfterClose = serial.writeAttempts
  serial.notifyReadable()
  serial.notifyWritable()
  equal(serial.writeAttempts, attemptsAfterClose, 'stale callbacks should be ignored after close')
}

function testFatalSerialError(): void {
  const { bridge, serial, transportStates } = startWithFakeSerial()
  serial.notifyError()
  equal(serial.closed, true, 'fatal USB error should close the IO instance')
  equal(transportStates[transportStates.length - 1], 'disconnected', 'fatal USB error should disconnect the transport')

  const attemptsAfterError = serial.writeAttempts
  serial.notifyWritable()
  equal(serial.writeAttempts, attemptsAfterError, 'callbacks from a failed serial instance should be stale')
  bridge.close()
}

function testExtendedStatusWithoutPresentation(): void {
  const { bridge, serial } = startWithFakeSerial()
  const statuses: StackChanStatus[] = []
  bridge.setStatusHandler((next) => statuses.push(next))

  const peerCapabilities = STACKCHAN_CAPABILITIES & ~StackChanCapability.STATUS_EXTENDED
  serial.enqueue(concatenate(hello(peerCapabilities), status(StackChanStatus.LISTENING)))
  serial.notifyReadable()

  equal(statuses.length, 2, 'status handler should receive its initial value and the Dock update')
  equal(statuses[0], StackChanStatus.IDLE, 'status handler should receive the current value when attached')
  equal(
    statuses[1],
    StackChanStatus.LISTENING,
    'extended status should depend on the receiving Firmware capability, not the sender capability',
  )
  equal(serial.writes.length, 1, 'valid extended status should not produce an error response')
  bridge.close()
}

trace('=== USB audio bridge IO test ===\n')
testOutputFullRetry()
testFatalSerialError()
testExtendedStatusWithoutPresentation()
testDynamicSpeakerVolume()
testHeadPtt()
testReleaseBeforeMicStarted()
testDetachedMicRetry()
trace('@@STACKCHAN_TEST:PASS@@\n')
