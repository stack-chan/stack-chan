import assert from 'node:assert/strict'
import { spawnSync } from 'node:child_process'
import { mkdtempSync, readFileSync, rmSync, writeFileSync } from 'node:fs'
import { tmpdir } from 'node:os'
import { join } from 'node:path'

// Exercise the same CLI used for board captures, with an independently specified trial.
const [file, plan] = process.argv.slice(2)
const lines = readFileSync(file, 'utf8').split(/\r?\n/)
const dir = mkdtempSync(join(tmpdir(), 'capture-check-'))
function check(rows, failure) {
  const path = join(dir, 'trial.log')
  writeFileSync(path, rows.join('\n'))
  const result = spawnSync(process.execPath, [join(import.meta.dirname, 'replay.mjs'), path, plan], {encoding:'utf8'})
  assert.ifError(result.error)
  if (failure) {
    assert.equal(result.status, 1)
    assert.match(result.stderr, failure)
  } else assert.equal(result.status, 0, result.stderr)
}
function retime(input, receipt) {
  return lines.map(line => line.replace(/(physical-input: )(panel|imu|accel|event) (.*)$/, (_, prefix, kind, data) => {
    const fields = data.split(' ')
    const at = Number(fields[0])
    fields[0] = input(at)
    if (kind === 'event') fields[9] = receipt(Number(fields[9]), at)
    return prefix + kind + ' ' + fields.join(' ')
  }))
}
try {
  check(lines)
  check(lines.filter(line => !/physical-input: (?:(?:imu|accel) (?:200|300) |event 300 4 )/.test(line)), /deep-equal/)
  const identity = tick => tick
  check(retime(identity, () => 0), /delivery outside/)
  check(retime(identity, (_, at) => at - 1), /delivery outside/)
  check(retime(identity, (_, at) => at + 501), /delivery outside/)
  check(retime(identity, (_, at) => at), undefined)
  check(retime(identity, (_, at) => at + 500))
  const wrapped = tick => (tick - 175) >>> 0
  check(retime(wrapped, wrapped))
  check(retime(wrapped, tick => tick + 2 ** 32 - 175))
  const epoch = 2 ** 32
  check(retime(identity, tick => tick + 3 * epoch))
  // On the Wasm fixture the middle callback at sample tick 150 is forwardSwipe.
  check(retime(identity, (tick, at) => at === 150 ? tick + epoch : tick), /observer outside capture window/)
  check(retime(identity, (tick, at) => at === 150 ? tick : tick + epoch), /observer outside capture window/)
  check(retime(identity, (_, at) => 2 * epoch + (at === 150 ? 300 : 301)), /observer clock moved backward|observer outside capture window/)
  check(retime(identity, (_, at) => at === 150 ? 300 : 301), /observer clock moved backward/)
  console.log('14 capture regressions passed')
} finally {
  rmSync(dir, {recursive:true, force:true})
}
