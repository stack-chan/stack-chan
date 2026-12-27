export default class MusePttCore extends Native('xs_muse_ptt_destructor') {
  constructor() {
    super()
    native('xs_muse_ptt_open').call(this)
  }
  begin(id, device) {
    return native('xs_muse_ptt_begin').call(this, id, device)
  }
  talk(held) {
    native('xs_muse_ptt_talk').call(this, held)
  }
  capture(bytes) {
    native('xs_muse_ptt_capture').call(this, bytes)
  }
  send(transport) {
    native('xs_muse_ptt_send').call(this, transport)
  }
  read(buffer) {
    return native('xs_muse_ptt_read').call(this, buffer)
  }
  poll() {
    return native('xs_muse_ptt_poll').call(this)
  }
  hangup() {
    return native('xs_muse_ptt_hangup').call(this)
  }
  endBody() {
    return native('xs_muse_ptt_end_body').call(this)
  }
  ack() {
    return native('xs_muse_ptt_ack').call(this)
  }
  close() {
    native('xs_muse_ptt_close').call(this)
  }
}
