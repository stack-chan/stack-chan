export default function setTime(ms) {
  native('xs_avatar_clock').call(null, ms)
}
