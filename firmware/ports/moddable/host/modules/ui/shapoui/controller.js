const kinds = { container: 1, label: 2, button: 3 }
const layouts = { absolute: 0, row: 1, column: 2, stack: 3 }
function rgb565({ r, g, b }) {
  return ((r & 248) << 8) | ((g & 252) << 3) | (b >> 3)
}

export class Avatar {
  design = 'simple'
  gesture = -1
  motion = true
  hand = ''
  constructor(state) {
    this.state = state
  }
}

export class AppBar {
  visible = true
  connecting = false
  battery = -1
}

export class DrawerMenu {
  buttons = []
  actions = new Map()
  opened = false
  scroll = 0
  get rows() {
    return this.page ? [{ label: 'Back' }, ...this.page.options] : this.buttons
  }
  reset() {
    this.page = null
    this.scroll = 0
  }
}

export class MainView {
  appBar = new AppBar()
  drawer = new DrawerMenu()
  effects = new Map()
  apps = new Map()
  createMiniAppContext = undefined
  get isFaceForeground() {
    return !this.current
  }
  subscribeScreenChange(listener) {
    return this.screens.subscribe(listener)
  }
  set dirty(value) {
    this.needsPaint = value
    if (value) this.invalidate?.()
  }
  get dirty() {
    return this.needsPaint
  }
  regions = new Int16Array(16)
  forceRefresh = true
  band = new ArrayBuffer(320 * 16 * 2)
  constructor(binding, screen, state, options = {}) {
    this.partial = options.partial !== false
    this.binding = binding
    this.screen = screen
    this.avatar = new Avatar(state)
    this.autoRender = options.autoRender !== false
    this.setDrawerButtons(options.drawerButtons ?? [])
    this.avatar.design = options.type ?? 'simple'
    this.miniApps = {
      register: (app, factory) => {
        if (this.apps.has(app.id)) throw new Error('duplicate mini app')
        const entry = { app, factory }
        this.apps.set(app.id, entry)
        return () => {
          if (this.apps.get(app.id) === entry) this.apps.delete(app.id)
        }
      },
    }
  }
  launchMiniApp(id) {
    if (!this.apps.has(id)) return false
    this.launch(id)
    return true
  }
  launch(id) {
    const { app, factory } = this.apps.get(id)
    const cleanups = []
    const context = (factory === undefined ? this.createMiniAppContext : factory)?.()
    const dispose = () => {
      while (cleanups.length) cleanups.pop()()
      context?.lifecycle.close()
    }
    let close
    try {
      const content = app.create({
        width: 320,
        height: 196,
        context,
        scope: { own: (fn) => cleanups.push(fn) },
        close: () => close?.(),
      })
      close = this.setMain({ kind: 'container', y: 44, height: 196, children: [content] }, dispose, app)
      return close
    } catch (e) {
      dispose()
      throw e
    }
  }
  update(_interval, state) {
    this.avatar.state = state
    if (this.autoRender) this.paint()
  }
  setFace(face) {
    this.avatar.design = typeof face === 'string' ? face : (face.design ?? 'simple')
    this.avatar.gesture = face.gesture ?? -1
    this.avatar.component = face.kind ? face : null
    this.dirty = true
  }
  setHandAnimation(name) {
    this.avatar.hand = name === 'none' ? '' : name
    this.dirty = true
  }
  setFaceMotionEnabled(enabled) {
    this.avatar.motion = enabled
  }
  setConnectionIndicator(visible) {
    this.appBar.connecting = visible
    this.dirty = true
  }
  createBalloon(text, options) {
    const node = { kind: 'balloon' }
    const update = (lines, explicit) => {
      // sc_balloon_header consists of 16 little-endian 16-bit words on CoreS3.
      const rows = lines.map((line) => new Uint8Array(ArrayBuffer.fromString(line)))
      const size = rows.reduce((n, row) => n + row.length, 0)
      if (size > 1024 || rows.length > 8) throw new RangeError('balloon capacity')
      const packet = new ArrayBuffer(32 + size)
      const header = new Int16Array(packet, 0, 16)
      const payload = new Uint8Array(packet, 32)
      const { left, right, top, bottom, width, height, tail } = options
      header.set([left, right, top, bottom, width, height].map((n) => n ?? -32768))
      header[6] = ['top-left', 'top-right', 'bottom-left', 'bottom-right'].indexOf(tail) + 1
      if (explicit) header[7] = rows.length
      let offset = 0
      rows.forEach((row, i) => {
        if (explicit) header[8 + i] = row.length
        payload.set(row, offset)
        offset += row.length
      })
      node.packet = packet
      this.dirty = true
    }
    node.behavior = { setText: (_, value) => update([value], false), setLines: (_, lines) => update(lines, true) }
    update([text], false)
    return node
  }
  addEffect(effect, key = effect) {
    this.effects.set(key, effect)
    this.dirty = true
  }
  removeEffect(effect) {
    for (const [key, value] of this.effects) if (value === effect) this.effects.delete(key)
    this.dirty = true
  }
  setMain(content, options, app) {
    this.showFace()
    const close = () => {
      if (this.current?.close !== close) return
      this.current = null
      this.screens?.returnToFace()
      this.dirty = true
      const callback = typeof options === 'function' ? options : options?.onClose
      callback?.()
    }
    this.current = { content, close }
    if (app) this.screens?.enterMiniApp(app.id, app.title)
    else this.screens?.enterSystemView()
    this.dirty = true
    return close
  }
  showFace() {
    this.current?.close()
  }
  setDrawerButtons(buttons) {
    this.drawer.buttons = buttons.map((b) => ({ ...b }))
    this.drawer.reset()
    this.dirty = true
  }
  addDrawerButton(button) {
    this.setDrawerButtons([...this.drawer.buttons, button])
  }
  removeDrawerButton(key) {
    this.unbindDrawerAction(key)
    this.setDrawerButtons(this.drawer.buttons.filter((b) => b.key !== key))
  }
  setDrawerButtonState(key, active) {
    const button = this.drawer.buttons.find((b) => b.key === key)
    if (button) {
      button.active = active
      this.dirty = true
    }
  }
  bindDrawerAction(key, callback) {
    if (typeof this[key] === 'function') return false
    this.drawer.actions.set(key, callback)
    return true
  }
  unbindDrawerAction(key) {
    this.drawer.actions.delete(key)
  }
  openDrawer() {
    this.drawer.opened = true
    this.dirty = true
  }
  closeDrawer() {
    this.drawer.opened = false
    this.drawer.reset()
    this.dirty = true
  }
  toggleDrawer() {
    if (this.drawer.opened) this.closeDrawer()
    else this.openDrawer()
  }
  onIdle() {}
  onTouchBegan(index, x, y) {
    this.touch = { index, x, y, scroll: this.drawer.scroll }
  }
  onTouchMoved(index, _x, y) {
    const d = this.drawer
    if (index === this.touch?.index && d.opened) {
      this.dirty = true
      d.scroll = Math.max(0, Math.min(d.rows.length * 44 - 240, this.touch.scroll + this.touch.y - y))
    }
  }
  onTouchEnded(index, x, y) {
    const start = this.touch
    if (start?.index !== index) return
    this.touch = null
    if (Math.abs(y - start.y) > 8 || Math.abs(x - start.x) > 8) return
    const d = this.drawer
    if (d.opened) {
      if (x < 160) return this.closeDrawer()
      const i = Math.floor((y + d.scroll) / 44)
      const row = d.rows[i]
      if (!row) return
      if (d.page && !i) {
        d.reset()
        this.dirty = true
        return
      }
      if (!d.page && row.options?.length) {
        d.page = row
        d.scroll = 0
        this.dirty = true
        return
      }
      const button = d.page ?? row
      if (d.page) button.value = row.value
      if (button.kind === 'toggle') button.active = !button.active
      this.closeDrawer()
      d.actions.get(button.key)?.(row.value)
    } else if (this.appBar.visible && y < 44 && x >= 276) this.openDrawer()
    else if (this.appBar.visible && y < 44 && x >= 232 && x < 276) {
      if (this.current) this.showFace()
      else
        this.setMain({
          kind: 'container',
          y: 44,
          height: 196,
          layout: 'column',
          children: Array.from(this.apps.values(), ({ app }) => ({
            kind: 'button',
            text: app.title,
            height: 44,
            onPress: () => this.launch(app.id),
          })),
        })
    } else if (!this.dirty) this.handlers[this.binding.hit(x, y)]?.()
  }
  mount(node, parent = 0) {
    if (node.kind === 'balloon') return this.binding.balloon(node.packet)
    const kind = kinds[node.kind]
    if (!kind) throw new TypeError('expected ShapoUI component')
    const id = this.binding.add(
      kind,
      parent,
      node.x ?? 0,
      node.y ?? 0,
      node.width ?? 320,
      node.height ?? 240,
      node.color ?? (kind === 2 ? 65535 : 0),
      layouts[node.layout ?? 'absolute'],
      node.gap ?? 0,
      node.padding ?? 0,
      node.text ?? '',
    )
    if (node.onPress) this.handlers[id] = node.onPress
    if (node.children) for (const child of node.children) this.mount(child, id)
  }
  paint(mode = 0) {
    const { binding, drawer, avatar, appBar, regions } = this
    if (this.dirty) {
      binding.reset()
      this.handlers = []
      for (const row of drawer.rows) binding.row(row.label, row.icon ?? '', row.kind === 'toggle', !!row.active)
      if (this.current) this.mount(this.current.content)
      else {
        if (avatar.component) this.mount(avatar.component)
        for (const effect of this.effects.values()) this.mount(effect)
      }
      this.dirty = false
    }
    const {
      eyes: { left, right },
      mouth,
      theme,
      emotion,
      breath,
    } = avatar.state
    const time = new Date()
    binding.prepare(
      appBar.visible,
      drawer.opened,
      drawer.scroll,
      appBar.connecting,
      time.getHours(),
      time.getMinutes(),
      appBar.battery,
      emotion,
      left.open,
      right.open,
      mouth.open,
      left.gazeX,
      left.gazeY,
      right.gazeX,
      right.gazeY,
      avatar.motion ? Math.round((breath - 1) * 4) : 0,
      rgb565(theme.primary),
      rgb565(theme.secondary),
      avatar.design,
      avatar.hand,
      avatar.gesture,
      avatar.motion,
    )
    if (mode || !this.partial) {
      this.forceRefresh = true
      return this.paintRect(mode === 2 ? 160 : 0, 0, mode === 2 ? 160 : 320, mode === 1 ? 44 : 240)
    }
    const count = binding.regions(regions.buffer, this.forceRefresh)
    this.forceRefresh = true
    for (let i = 0; i < count * 4; i += 4) this.paintRect(regions[i], regions[i + 1], regions[i + 2], regions[i + 3])
    this.forceRefresh = false
  }
  paintRect(x, top, w, h) {
    const { screen, binding, band } = this
    const step = Math.floor(band.byteLength / (w * 2))
    screen.begin(x, top, w, h)
    try {
      for (let y = top; y < top + h; y += step) {
        const rows = Math.min(step, top + h - y)
        binding.band(band, x, y, w, rows)
        screen.send(band, 0, w * rows * 2)
      }
    } finally {
      screen.end()
    }
  }
  close() {
    if (!this.binding) return
    try {
      this.showFace()
    } finally {
      this.releaseTouch?.()
      this.binding.close()
      this.binding = null
    }
  }
}
