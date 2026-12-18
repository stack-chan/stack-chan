import { describe, expect, it } from 'vitest'
import { keyTimeAtPointer, nearestKeyTime, snapKeyTime } from './timeline-geometry'

describe('timeline pointer editing', () => {
  it('finds exact and nearest keys independently of their order in the DOM', () => {
    const times = [0, 3600, 3900, 4000]
    expect(nearestKeyTime(times, 4000)).toBe(4000)
    expect(nearestKeyTime(times, 3840)).toBe(3900)
    expect(nearestKeyTime(times, 3951)).toBe(4000)
    expect(nearestKeyTime(times, 3950)).toBe(3900)
    expect(nearestKeyTime(times, -1)).toBe(0)
    expect(nearestKeyTime(times, 6000)).toBe(4000)
    expect(nearestKeyTime([], 4000)).toBeUndefined()
  })

  it('keeps a nearby exact cue time and uses pixel distance at each zoom', () => {
    const cues = [0, 2587, 5000]
    expect(keyTimeAtPointer(2563, 1000, 6000, 100, cues)).toBe(2587)
    expect(keyTimeAtPointer(2563, 2000, 6000, 100, cues)).toBe(2600)
    expect(keyTimeAtPointer(-12, 1000, 6000, 100, [])).toBe(0)
    expect(keyTimeAtPointer(6001, 1000, 6000, 100, [])).toBe(5999)
  })

  it('snaps pointer movement and leaves all legal scene endpoints reachable', () => {
    expect(snapKeyTime(2468, 6000, 100)).toBe(2500)
    expect(snapKeyTime(2449, 6000, 100)).toBe(2400)
    expect(snapKeyTime(-40, 6000, 100)).toBe(0)
    expect(snapKeyTime(7000, 6000, 100)).toBe(5999)
    expect(snapKeyTime(6039, 6040, 100)).toBe(6039)
    expect(snapKeyTime(1, 1, 1)).toBe(0)
  })
})
