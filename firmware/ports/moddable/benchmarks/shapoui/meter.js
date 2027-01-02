export function now() { return native('xs_ui_now').call(null) }
export function report(message) { native('xs_ui_report').call(null, message) }
