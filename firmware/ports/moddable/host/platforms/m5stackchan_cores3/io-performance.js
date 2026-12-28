import Time from 'time'

export default Object.freeze({
  now() {
    const micros = Time.microseconds
    return Number.isFinite(micros) ? micros / 1000 : Time.ticks
  },
  reset() {
    native('xs_io_reset')()
  },
  mark(kind, at) {
    native('xs_io_mark')(kind, at)
  },
  stats() {
    return native('xs_io_stats')()
  },
  levels(target) {
    return native('xs_io_audio_levels')(target)
  },
  setMainPriority(priority) {
    return native('xs_io_main_priority')(priority)
  },
})
