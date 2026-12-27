export default {
  begin() {
    native('xs_stackchan_wifi_auth_observer_begin').call(this)
  },
  timedOut() {
    return native('xs_stackchan_wifi_auth_observer_timed_out').call(this)
  },
}
