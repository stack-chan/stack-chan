import assert from 'node:assert/strict'
import { crc32 } from 'node:zlib'
import { readFileSync } from 'node:fs'
import { Hub, origin, hardware, opus, decode } from './hub.mjs'

export function packageModule(path) {
  const pkg = readFileSync(path)
  assert.equal(pkg.toString('ascii', 0, 4), 'SCM1')
  assert.equal(pkg.readUInt32LE(4), pkg.length - 20)
  assert.equal(pkg.readUInt32LE(8), crc32(pkg.subarray(20)))
  assert.equal(pkg.readUInt32LE(16), crc32(pkg.subarray(0, 16)))
  return new WebAssembly.Module(pkg.subarray(20))
}

const OK = 0, UNAVAILABLE = -2, BUSY = -3, LIMIT = -5
const textPref = value => ({ kind: 3, data: Buffer.from(value) })
const cstring = bytes => bytes.toString('utf8').split('\0', 1)[0]

export class Host {
  hub = new Hub()
  prefs = new Map([
    ['stackchanAI/baseUrl', textPref(origin)],
    ['stackchanAI/hardwareId', textPref(hardware)],
  ])
  now = 0
  ops = new Set()
  screen = 0
  screenId = 0
  draws = []
  writes = 0
  output = 0
  drains = 0
  onDrain
  handles = new Map()
  nextHandle = 1
  scheduled = 0

  boot(module) {
    assert.equal(this.handles.size, 0, 'previous guest released its workers')
    this.hub.channels.clear()
    this.instance = new WebAssembly.Instance(module, {stackchan: {call: (op, addr, len) => {
      this.ops.add(op)
      const bytes = Buffer.from(this.instance.exports.memory.buffer, addr, len)
      return this.call(op, bytes)
    }}})
    assert.equal(this.instance.exports.stackchan_abi_version(), 1)
    this.event(0)
    this.event(3)
  }

  event(event) { return this.instance.exports.stackchan_event(event) }

  tick(ms = 100) {
    this.now += ms
    this.event(4)
  }

  until(test, message, maxTicks = 600) {
    for (let i = 0; !test() && i < maxTicks; ++i) this.tick()
    assert.ok(test(), message + ' at ' + this.now + 'ms; requests ' + this.hub.requests.slice(-6))
  }

  preference(op, b) {
    const name = cstring(b.subarray(0, 16)) + '/' + cstring(b.subarray(16, 32))
    if (op === 92) { this.prefs.delete(name); return OK }
    if (op === 91) {
      const kind = b.readUInt32LE(32), len = b.readUInt32LE(36)
      this.prefs.set(name, {kind, data: Buffer.from(b.subarray(44, 44 + len))})
      return OK
    }
    const pref = this.prefs.get(name)
    b.fill(0, 32)
    if (!pref) return OK
    if (pref.data.length + (pref.kind === 3 ? 1 : 0) > b.length - 44) return LIMIT
    b.writeUInt32LE(pref.kind, 32)
    b.writeUInt32LE(pref.data.length, 36)
    pref.data.copy(b, 44)
    return OK
  }

  http(op, b) {
    if (op === 23) { this.body = undefined; return OK }
    if (op === 22) {
      assert.ok(this.body)
      const n = this.body.copy(b, 4)
      this.body = this.body.subarray(n)
      b.writeUInt32LE(n, 0)
      return OK
    }
    assert.equal(this.body, undefined, 'previous HTTP response is still open')
    let pos = 24
    const fields = [4, 8, 12, 16].map(index => {
      const len = b.readUInt32LE(index)
      const value = b.toString('utf8', pos, pos + len)
      pos += len
      return value
    })
    assert.equal(pos, b.length)
    const [status, json] = this.hub.http(b.readUInt32LE(0) & 255, ...fields)
    this.body = Buffer.from(JSON.stringify(json))
    b.writeInt32LE(status, 20)
    return OK
  }

  connection(packet) {
    const id = packet.readUInt32LE(0), op = packet.readUInt32LE(4)
    const body = packet.subarray(8)
    if (op === 426) {
      assert.equal(id, 0)
      if (this.handles.size === 2) return BUSY
      const url = body.toString('utf8', 8, 8 + body.readUInt32LE(0))
      const lane = this.hub.open(url)
      const handle = this.nextHandle++
      this.handles.set(handle, lane)
      packet.writeUInt32LE(handle)
      return OK
    }
    const lane = this.handles.get(id)
    if (!lane) return UNAVAILABLE
    if (op === 422) this.handles.delete(id)
    return this.websocket(op, body, lane)
  }

  websocket(op, b, lane) {
    if (op === 422) { this.hub.channels.delete(lane); return OK }
    const queue = this.hub.channels.get(lane)
    if (!queue) return UNAVAILABLE
    if (op === 425) {
      if (this.failNextPlaybackAck && lane === 'ensemble' &&
          JSON.parse(b.toString()).type === 'ensemble.playback.ack') {
        this.failNextPlaybackAck = false
        return UNAVAILABLE
      }
      this.hub.send(lane, b.toString())
      return OK
    }
    assert.equal(op, 427)
    const {kind, data = Buffer.alloc(0)} = queue.shift() ?? {kind: 0}
    assert.ok(data.length <= b.length - 8)
    b.writeUInt32LE(kind, 0)
    b.writeUInt32LE(data.length, 4)
    data.copy(b, 8)
    return OK
  }

  call(op, b) {
    if (op >= 90 && op <= 92) return this.preference(op, b)
    if (op >= 21 && op <= 23) return this.http(op, b)
    if (op === 550) return this.connection(b)
    switch (op) {
      case 8: b.writeUInt32LE(1); return OK
      case 11: assert.ok(!this.ownsAudio); this.ownsAudio = true; return OK
      case 12: case 13: assert.ok(this.ownsAudio); return OK
      case 15:
        assert.ok(this.ownsAudio)
        assert.equal(b.readUInt32LE(), 24000)
        assert.deepEqual(b.subarray(4), this.decoded, 'speaker must receive the decoded frame')
        this.writes += (b.length - 4) / 2
        return OK
      case 16: case 374:
        this.ownsAudio = false
        this.output = this.writes
        return OK
      case 25: return OK
      case 32: this.scheduled = b.readUInt32LE(); return OK
      case 34:
        b.fill(0)
        b.writeUInt32LE(this.writes)
        b.writeUInt32LE(this.output, 4)
        b.writeUInt32LE(24000, 8)
        return OK
      case 35: b.fill(0); b.writeBigUInt64LE(BigInt(this.now) * 1000n); return OK
      case 79:
        assert.ok(this.ownsAudio)
        ++this.drains
        this.onDrain?.()
        this.output = this.writes
        return OK
      case 150:
        this.screen = ++this.screenId
        b.writeUInt32LE(this.screen)
        return OK
      case 151: case 152: this.screen = 0; return OK
      case 153: b.writeUInt32LE(this.screen); return OK
      case 154: case 155: case 156: case 370:
        this.draws.push({op, bytes: Buffer.from(b)})
        return OK
      case 256: this.balloon = b.toString('utf8', 32); return OK
      case 473: b.writeBigUInt64LE(BigInt(this.now)); return OK
      case 510: assert.equal(b.readUInt32LE(), 24000); assert.equal(b.readUInt32LE(4), 20); return OK
      case 512:
        assert.equal(b.readUInt32LE(), opus.length)
        assert.deepEqual(b.subarray(4, 4 + opus.length), opus)
        this.decoded = decode(b.subarray(4, 4 + opus.length))
        this.decoded.copy(b, 1280)
        return 480
      case 513: return OK
      default: throw new Error('unhandled host operation ' + op)
    }
  }
}
