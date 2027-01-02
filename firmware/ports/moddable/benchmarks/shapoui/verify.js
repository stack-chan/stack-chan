// Only after timing: replay window writes in RAM and compare to a full redraw.
// Use one shadow and stream the reference bands to stay inside the XS heap.
export function verify(ui, cases) {
  const lcd = ui.screen
  const shadow = new Uint8Array(320 * 240 * 2)
  let start, width, compare, pixels
  ui.screen = {
    begin(x,y,w) {
      start = (y * 320 + x) * 2
      width = w * 2
    },
    send(buffer,offset,length) {
      const bytes = new Uint8Array(buffer,offset,length)
      pixels += length / 2
      for (let i=0;i<length;i+=width) {
        if (compare) {
          for (let j=0;j<width;++j)
            if (shadow[start+j] !== bytes[i+j]) throw new Error('pixel mismatch '+(start+j))
        } else shadow.set(bytes.subarray(i,i+width),start)
        start += 640
      }
    },
    end() {}
  }
  function check(change, expected) {
    compare = false
    ui.partial = true
    ui.paint()
    change()
    pixels = 0
    ui.paint()
    if (expected !== undefined && pixels !== expected) throw new Error('unexpected area '+pixels+' expected '+expected)
    compare = true
    ui.partial = false
    ui.paint()
  }
  try {
    ui.forceRefresh = true
    cases(check)
  } finally {
    ui.screen = lcd
    ui.forceRefresh = true
    ui.partial = true
    ui.paint()
  }
}
