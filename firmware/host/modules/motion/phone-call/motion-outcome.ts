type Angles = { y: number; p: number }

const degrees = 180 / Math.PI
const tolerance = 1.2
export function motionOutcome(before: Angles, target: Angles, actual: Angles) {
  let moved = false
  let partial = false
  for (const axis of ['y', 'p'] as const) {
    const intended = (target[axis] - before[axis]) * degrees
    const measured = (actual[axis] - before[axis]) * degrees
    if (!Number.isFinite(measured) || !Number.isFinite(intended)) return 'invalid'
    if (Math.abs(intended) < 0.1) {
      if (Math.abs(measured) > tolerance) return 'drift'
      continue
    }
    moved = true
    const progress = measured * Math.sign(intended)
    if (progress < -0.1) return 'reversed'
    if (progress < Math.min(1, Math.abs(intended) / 2)) return 'stalled'
    if (progress > Math.abs(intended) + tolerance) return 'overshot'
    if (Math.abs(intended) - progress > tolerance) partial = true
  }
  return moved ? (partial ? 'partial' : 'reached') : 'at-limit'
}
