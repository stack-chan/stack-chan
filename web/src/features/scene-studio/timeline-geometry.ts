export function nearestKeyTime(times: readonly number[], time: number) {
  let low = 0
  let high = times.length
  while (low < high) {
    const mid = Math.floor((low + high) / 2)
    if (times[mid] < time) low = mid + 1
    else high = mid
  }
  const before = times[low - 1]
  const after = times[low]
  if (before === undefined) return after
  if (after === undefined) return before
  return time - before <= after - time ? before : after
}

export function snapKeyTime(rawTime: number, durationMs: number, step: number) {
  if (rawTime >= durationMs - 1) return durationMs - 1
  return Math.max(0, Math.min(durationMs - 1, Math.round(rawTime / step) * step))
}

export function keyTimeAtPointer(
  time: number,
  laneWidth: number,
  durationMs: number,
  step: number,
  cueTimes: readonly number[]
) {
  const nearest = nearestKeyTime(cueTimes, time)
  const distancePx = nearest === undefined ? Infinity : (Math.abs(time - nearest) * laneWidth) / durationMs
  return nearest !== undefined && distancePx <= 6 ? nearest : snapKeyTime(time, durationMs, step)
}
