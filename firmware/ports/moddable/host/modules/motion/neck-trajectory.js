export function neckTargetRad(from, goal, elapsedUs, durationUs) {
  return native('xs_neck_target_rad').call(null, from, goal, elapsedUs, durationUs)
}
