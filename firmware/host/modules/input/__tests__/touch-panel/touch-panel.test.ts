import type { TouchPanelInputEvent } from 'input-event'
import { assert, equal } from 'testing/assert'
import Time from 'time'
import Timer from 'timer'
import TouchPanel from 'touch-panel'

class FakeTouchPanelDriver {
  static current: FakeTouchPanelDriver | undefined

  closed = false
  sampleCount = 0
  #samples: number[][] = []

  constructor(_options: unknown) {
    FakeTouchPanelDriver.current = this
  }

  sample(): number[] {
    this.sampleCount += 1
    return this.#samples.shift() ?? []
  }

  queue(...samples: number[][]): void {
    this.#samples.push(...samples)
  }

  close(): void {
    this.closed = true
  }
}

function wait(milliseconds: number): Promise<void> {
  return new Promise((resolve) => Timer.set(() => resolve(), milliseconds))
}

async function waitForSampleCount(driver: FakeTouchPanelDriver, count: number): Promise<void> {
  const deadline = Time.ticks + 500
  while (driver.sampleCount < count) {
    assert(Time.ticks < deadline, `TouchPanel should poll at least ${count} samples`)
    await wait(5)
  }
}

function assertPressAndRelease(events: TouchPanelInputEvent[], label: string): void {
  equal(events.length, 2, `${label} should receive two events`)
  equal(events[0].gesture, 'press', `${label} should receive press first`)
  equal(events[1].gesture, 'release', `${label} should receive release second`)
}

class BufferedTouchPanelDriver extends FakeTouchPanelDriver {
  readonly buffers = new Set<number[]>()
  #queue: (number[] | null | { fallback: number[] })[] = []

  sample(target?: number[]): number[] {
    assert(target, 'the caller should supply a reusable buffer')
    this.sampleCount++
    this.buffers.add(target)
    const sample = this.#queue.shift()
    if (sample === null) {
      target[0] = 99
      throw new Error('injected partial read')
    }
    if (!sample) return target
    if (!Array.isArray(sample)) return sample.fallback
    target.length = sample.length
    for (let index = 0; index < sample.length; index++) target[index] = sample[index]
    return target
  }

  queueBuffered(...samples: (number[] | null | { fallback: number[] })[]): void {
    this.#queue.push(...samples)
  }
}

async function testBorrowedSamples(): Promise<void> {
  const panel = new TouchPanel(BufferedTouchPanelDriver, { interval: 10 })
  const driver = FakeTouchPanelDriver.current
  if (!(driver instanceof BufferedTouchPanelDriver))
    throw new Error('TouchPanel should instantiate its buffered driver')
  const fallback = [0, 1, 0]
  driver.queueBuffered([0, 1, 0], null, { fallback }, [0, 0, 0])
  const events: TouchPanelInputEvent[] = []
  let retained: readonly number[] = []
  panel.subscribe((event) => {
    events.push(event)
    if (event.gesture === 'press') retained = panel.sample
  })
  panel.start()
  await waitForSampleCount(driver, 2)
  equal(panel.sample.join(','), '0,1,0', 'failed reads must not publish partial data')
  await waitForSampleCount(driver, 4)
  panel.close()
  assertPressAndRelease(events, 'buffered driver')
  equal(panel.sample.join(','), '0,0,0', 'sample should show the latest reading')
  equal(retained.join(','), '0,1,0', 'retained samples must survive later reads')
  equal(driver.buffers.size, 2, 'polling should reuse the same two buffers')
  equal(fallback.join(','), '0,1,0', 'a driver-owned result must not become a writable buffer')
}

async function runTest(): Promise<void> {
  FakeTouchPanelDriver.current = undefined
  const touchPanel = new TouchPanel(FakeTouchPanelDriver, { interval: 10 })
  const driver = FakeTouchPanelDriver.current
  assert(driver, 'TouchPanel should instantiate its driver')
  equal(touchPanel.sample.length, 0, 'sample should be empty before the first poll')

  const legacyEvents: TouchPanelInputEvent[] = []
  const subscriberEvents: TouchPanelInputEvent[] = []
  const survivingEvents: TouchPanelInputEvent[] = []
  touchPanel.onEvent = (event) => legacyEvents.push(event)
  touchPanel.subscribe(() => {
    throw new Error('injected listener failure')
  })
  const unsubscribe = touchPanel.subscribe((event) => subscriberEvents.push(event))
  touchPanel.subscribe((event) => survivingEvents.push(event))

  driver.queue([0, 1, 0], [0, 0, 0])
  touchPanel.start()
  await waitForSampleCount(driver, 2)
  equal(touchPanel.sample.join(','), '0,0,0', 'sample should expose the latest raw channel values')

  assertPressAndRelease(legacyEvents, 'legacy onEvent')
  assertPressAndRelease(subscriberEvents, 'subscriber')
  assertPressAndRelease(survivingEvents, 'surviving subscriber')
  const tap = subscriberEvents[1].tap
  assert(tap, 'release should include tap details')
  assert(tap.durationMs >= 0 && tap.durationMs <= 300, 'tap duration should remain inside the recognizer limit')
  equal(tap.maxMovement, 0, 'stable tap should not report movement')
  equal(tap.position, 0, 'center tap should report center position')

  unsubscribe()
  driver.queue([1, 0, 0], [0, 0, 0])
  await waitForSampleCount(driver, 4)

  equal(subscriberEvents.length, 2, 'unsubscribe should stop only the selected listener')
  equal(legacyEvents.length, 4, 'legacy onEvent should remain compatible')
  equal(survivingEvents.length, 4, 'another subscriber should continue receiving events')

  touchPanel.close()
  const samplesAfterClose = driver.sampleCount
  driver.queue([0, 1, 0])
  await wait(30)
  equal(driver.sampleCount, samplesAfterClose, 'close should stop polling')
  equal(survivingEvents.length, 4, 'close should stop sampling and clear subscribers')
  equal(driver.closed, true, 'close should release the touch panel driver')

  await testBorrowedSamples()

  trace('@@STACKCHAN_TEST:PASS@@\n')
}

runTest().catch((error) => {
  trace('@@STACKCHAN_TEST:FAIL@@\n')
  trace(`TouchPanel test failed: ${String(error)}\n`)
  throw error
})
