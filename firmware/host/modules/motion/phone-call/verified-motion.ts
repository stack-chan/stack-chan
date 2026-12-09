import type { MotionCompletion } from 'motion-controller'
import { motionOutcome } from 'phone-motion-outcome'
import SCServo from 'protocols/scservo'
import type { Maybe, Rotation } from 'stackchan-util'
import Time from 'time'
import Timer from 'timer'

export function setVerifiedPosition(
  pan: SCServo,
  tilt: SCServo,
  yawRaw: number | undefined,
  pitchRaw: number,
  duration: number,
  before: Rotation,
  target: Rotation,
  getRotation: (done: (value: Maybe<Rotation>) => void) => void,
  complete?: MotionCompletion,
) {
  const issued = Time.ticks
  const elapsed = () => Time.delta(issued, Time.ticks)
  const pair = (v: Rotation) => [v.y, v.p].map((angle) => Math.round((angle * 1800) / Math.PI) / 10).join(',')
  function sampleAt(ms: number, phase: 'early' | 'travel' | 'settle') {
    Timer.set(
      () =>
        getRotation((sample) => {
          const at = elapsed()
          if (sample.success === false) {
            if (phase === 'early') {
              sampleAt(duration, 'travel')
              return
            }
            complete?.(new Error(sample.reason ?? 'Position readback failed'))
            return
          }
          const actual = sample.value
          const outcome = motionOutcome(before, target, actual)
          trace(
            `[scservo] goal position phase=${phase} elapsedMs=${at} before=${pair(before)} target=${pair(target)} actual=${pair(actual)} outcome=${outcome}\n`,
          )
          if (phase === 'early') {
            sampleAt(duration, 'travel')
            return
          }
          if ((outcome === 'partial' || outcome === 'stalled') && phase === 'travel' && at < duration + 180) {
            sampleAt(Math.min(duration + 180, at + 110), 'settle')
            return
          }
          complete?.(
            ['reached', 'partial', 'at-limit'].includes(outcome)
              ? undefined
              : new Error(`Unconfirmed motion: ${outcome}`),
          )
        }),
      Math.max(1, ms - elapsed()),
    )
  }
  SCServo.setPairPosition(pan, tilt, yawRaw, pitchRaw, duration, (error) => {
    if (error) {
      complete?.(error)
      return
    }
    if (duration >= 100) sampleAt(55, 'early')
    else sampleAt(duration, 'travel')
  })
}
