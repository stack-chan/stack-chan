import Resource from 'Resource'
import { NativeFace } from 'avatar-dsl/native'
import Bitmap from 'commodetto/Bitmap'
import BufferOut from 'commodetto/BufferOut'

class Screen extends BufferOut {
  start() {}
  stop() {}
}

const display = new Screen({ width: 320, height: 240, pixelFormat: Bitmap.RGB565LE })
Object.defineProperty(globalThis, 'screen', { configurable: true, value: display })
const code = new Resource('clipped-rectangles.avbc')
const context = new Float32Array(41)
context.set([320, 240, 1])
const face = new NativeFace(null, { left: 0, right: 0, top: 0, bottom: 0 })
face.initialize(code, code, context, context)
face.setMotionsEnabled(false)
const app = new Application(null, { pixels: 320 * 16, contents: [face] })
display.context.onIdle()
const pixels = new Uint16Array(display.buffer)
for (let y = 0; y < 240; y++) {
  for (let x = 0; x < 320; x++) {
    const color = x >= 6 && x < 11 && y >= 5 && y < 8 ? 2016 : x >= 2 && x < 14 && y >= 3 && y < 11 ? 31 : 0
    if (pixels[y * 320 + x] !== color) throw new Error(`AVDS pixel mismatch at ${x},${y}: ${pixels[y * 320 + x]}`)
  }
}
app.remove(face)
face.close()

function comparePreset(name) {
  const packet = new Resource(`${name}.golden`)
  const view = new DataView(packet)
  const codeBytes = view.getUint32(0, true)
  const count = view.getUint32(4, true)
  const ctx = new Float32Array(packet.slice(8, 172))
  const code = packet.slice(172, 172 + codeBytes)
  const content = new NativeFace(null, { left: 0, right: 0, top: 0, bottom: 0 })
  content.initialize(code, code, ctx, ctx, 50000, 96)
  content.setMotionsEnabled(false)
  app.add(content)
  display.context.onIdle()
  const actual = new Int32Array(96 * 8)
  const snapshot = new Float32Array(41)
  if (content.snapshot(snapshot, actual) !== count) throw new Error(name + ' command count')
  for (let i = 0; i < ctx.length; i++) if (snapshot[i] !== ctx[i]) throw new Error(name + ' context ' + i)
  let offset = 172 + codeBytes
  for (let i = 0; i < count * 8; i++, offset += 4)
    if (actual[i] !== view.getInt32(offset, true)) throw new Error(name + ' command word ' + i)
  let index = 0
  for (; offset < packet.byteLength; offset += 6) {
    const end = index + view.getUint32(offset, true)
    const color = view.getUint16(offset + 4, true)
    while (index < end) {
      if (pixels[index] !== color) throw new Error(`${name} pixel ${index % 320},${Math.floor(index / 320)}`)
      index++
    }
  }
  if (index !== pixels.length) throw new Error(`${name} reference size`)
  trace(`AVDS ${name} commands=${count} identicalPixels=${index}\n`)
  app.remove(content)
  content.close()
}
for (const name of ['default_face', 'aokko_face', 'omega_mouth']) comparePreset(name)
trace('ok\n')
