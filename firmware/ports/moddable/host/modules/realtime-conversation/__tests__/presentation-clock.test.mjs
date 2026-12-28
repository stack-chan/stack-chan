// Copyright (c) 2026 Shinya Ishikawa
// SPDX-License-Identifier: Apache-2.0

import assert from 'node:assert/strict'
import { readFileSync } from 'node:fs'
import test from 'node:test'

const source = readFileSync(new URL('../../../platforms/m5stackchan_cores3/io-performance.js', import.meta.url), 'utf8')
  .replace("import Time from 'time'", '')
  .replace('export default', 'return')
const load = new Function('Time', source)

test('stock CoreS3 provides elapsed milliseconds for short transcript deadlines', () => {
  const clock = { ticks: 9100 }
  const performance = load(clock)
  const start = performance.now()
  clock.ticks += 300
  assert.equal(performance.now() - start, 300)
})

test('the diagnostic CoreS3 clock retains sub-millisecond precision', () => {
  const clock = { ticks: 9100, microseconds: 9100125 }
  assert.equal(load(clock).now(), 9100.125)
})
