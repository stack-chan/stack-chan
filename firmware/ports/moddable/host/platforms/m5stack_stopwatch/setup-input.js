function createButton(Button) {
  const button = new Button()
  let onChanged
  const adapter = {
    read: () => button.pressed,
    get onChanged() {
      return onChanged
    },
    set onChanged(callback) {
      onChanged = callback
      button.onChanged = callback ? () => onChanged?.call(adapter) : undefined
    },
  }
  return adapter
}

export default function setupInput(done) {
  const { peripheral } = globalThis.device
  globalThis.button = {
    a: createButton(peripheral.button.A),
    b: createButton(peripheral.button.B),
  }
  done?.()
}
