export default class Binding extends Native('xs_shapo_delete') {
  constructor() {
    super()
    native('xs_shapo_create').call(this)
  }
  close() {
    native('xs_shapo_close').call(this)
  }
  balloon(packet) {
    native('xs_shapo_balloon').call(this, packet)
  }
  reset() {
    native('xs_shapo_reset').call(this)
  }
  add(kind, parent, x, y, w, h, color, layout, gap, padding, text) {
    return native('xs_shapo_add').call(this, kind, parent, x, y, w, h, color, layout, gap, padding, text)
  }
  row(label, icon, toggle, active) {
    native('xs_shapo_row').call(this, label, icon, toggle, active)
  }
  hit(x, y) {
    return native('xs_shapo_hit').call(this, x, y)
  }
  prepare(
    visible,
    opened,
    scroll,
    connecting,
    hour,
    minute,
    battery,
    emotion,
    left,
    right,
    mouth,
    lx,
    ly,
    rx,
    ry,
    breath,
    fg,
    bg,
    design,
    hand,
    gesture,
    motion,
  ) {
    native('xs_shapo_prepare').call(
      this,
      visible,
      opened,
      scroll,
      connecting,
      hour,
      minute,
      battery,
      emotion,
      left,
      right,
      mouth,
      lx,
      ly,
      rx,
      ry,
      breath,
      fg,
      bg,
      design,
      hand,
      gesture,
      motion,
    )
  }
  regions(buffer, force) {
    return native('xs_shapo_regions').call(this, buffer, force)
  }
  band(buffer, x, y, w, h) {
    native('xs_shapo_band').call(this, buffer, x, y, w, h)
  }
}
