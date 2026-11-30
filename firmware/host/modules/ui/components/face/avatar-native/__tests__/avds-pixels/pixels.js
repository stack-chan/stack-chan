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
new Application(null, { pixels: 320 * 16, contents: [face] })
display.context.onIdle()
const pixels = new Uint16Array(display.buffer)
for (let y = 0; y < 240; y++) {
  for (let x = 0; x < 320; x++) {
    const color = x >= 6 && x < 11 && y >= 5 && y < 8 ? 2016 : x >= 2 && x < 14 && y >= 3 && y < 11 ? 31 : 0
    if (pixels[y * 320 + x] !== color) throw new Error(`AVDS pixel mismatch at ${x},${y}: ${pixels[y * 320 + x]}`)
  }
}
face.close()
trace('ok\n')
