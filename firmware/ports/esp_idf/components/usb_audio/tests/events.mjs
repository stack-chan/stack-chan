import assert from 'node:assert/strict'
import { spawnSync } from 'node:child_process'
import { registerHooks } from 'node:module'

const source = new URL('../../../../moddable/host/modules/usb-audio/', import.meta.url)
registerHooks({
  resolve(specifier, context, next) {
    return specifier === 'stackchan-usb-media-session'
      ? { url: new URL('media-session.ts', source).href, shortCircuit: true }
      : next(specifier, context)
  },
})
const { StackChanEventEncoder, StackChanEventDecoder, encodeStackChanFrame, decodeStackChanFrame } =
  await import(new URL('protocol.ts', source))
const encoder = new StackChanEventEncoder()
const decoder = new StackChanEventDecoder()
const hex = frame => Buffer.from(encodeStackChanFrame(frame)).toString('hex')
const hello = caps => {
  const payload = Buffer.alloc(8)
  payload.writeUInt32LE(4096)
  payload.writeUInt32LE(caps, 4)
  return hex({ type: 0, flags: 1, sequence: 0, payload })
}
const small = Buffer.from('{"schema":"stackchan.event.v1","type":"conversation.start"}')
const large = Buffer.alloc(65536)
for (let i = 0; i < large.length; ++i) large[i] = (37 * i) & 255
const a = encoder.encode(large, 640), b = encoder.encode(small, 16)
const frames = [a[0], b[0], ...a.slice(1), ...b.slice(1), ...encoder.encode(Buffer.alloc(0))]
const script = [hello(0x23f), hex(b[0]), hello(0x63f), ...frames.map(hex), 'exit', ''].join('\n')
const result = spawnSync(process.argv[2], ['events'], { input: script, encoding: 'utf8' })
assert.equal(result.status, 0, result.stderr)
const lines = result.stdout.trimEnd().split(/\r?\n/)
const read = line => decodeStackChanFrame(Buffer.from(line, 'hex'))
assert.equal(Buffer.from(read(lines[0]).payload).readUInt32LE(4), 0x63f)
assert.equal(lines[1], '')
assert.equal(read(lines[2]).flags, 2)
const complete = []
for (const line of lines.slice(3)) {
  const message = decoder.push(read(line))
  if (message) complete.push(Buffer.from(message))
}
assert.deepEqual(complete, [large, small, Buffer.alloc(0)])
console.log('Original USB EVENT encoder/decoder: negotiation, interleaved messages, 64 KiB and empty payload passed')
