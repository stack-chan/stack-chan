import assert from 'node:assert/strict'
import { spawnSync } from 'node:child_process'
import { existsSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from 'node:fs'
import { tmpdir } from 'node:os'
import { join } from 'node:path'
import { test } from 'node:test'
import { fileURLToPath } from 'node:url'

const script = fileURLToPath(new URL('./hardware-test.mjs', import.meta.url))

function fixture(t, cases, sdk = '10.1.1') {
  const directory = mkdtempSync(join(tmpdir(), 'stackchan-hardware-test-'))
  t.after(() => rmSync(directory, { recursive: true, force: true }))
  const plan = join(directory, 'plan.json')
  const report = join(directory, 'report.json')
  const archive = join(directory, 'demo.xsa')
  writeFileSync(plan, JSON.stringify({ sdk, cases }))
  writeFileSync(archive, 'original')
  const cli = (command, ...args) =>
    spawnSync(process.execPath, [script, command, '--report', report, ...args], { encoding: 'utf8' })
  const start = () => cli('start', '--plan', plan, '--port', 'COM6')
  const load = () => JSON.parse(readFileSync(report, 'utf8'))
  return { cli, start, load, archive, report }
}

test('resumes the next case and preserves pass, fail, skip and notes', (t) => {
  const { cli, start, load } = fixture(
    t,
    ['screen', 'audio', 'sd'].map((id) => ({ id, instruction: `Check ${id}` })),
  )
  assert.equal(start().status, 0)
  assert.equal(start().status, 2)
  assert.equal(cli('record', '--case', 'audio', '--result', 'pass').status, 2)
  assert.equal(cli('record', '--case', 'screen', '--result', 'pass', '--note', '表示OK').status, 0)
  assert.equal(JSON.parse(cli('next').stdout).next.id, 'audio')
  assert.equal(cli('record', '--case', 'audio', '--result', 'fail', '--note', 'No tone').status, 0)
  assert.equal(cli('record', '--case', 'sd', '--result', 'skip', '--note', 'No card').status, 0)
  assert.equal(JSON.parse(cli('next').stdout).next, null)
  assert.deepEqual(JSON.parse(cli('status').stdout).counts, { pass: 1, fail: 1, skip: 1, pending: 0 })
  assert.deepEqual(
    load().cases.map((entry) => entry.result.note),
    ['表示OK', 'No tone', 'No card'],
  )
})

test('a flash requires the bound port and exactly the archive identified in the report', (t) => {
  const { cli, start, load, archive } = fixture(t, [{ id: 'jump', instruction: 'Open JUMP', xsa: 'demo.xsa' }])
  assert.equal(start().status, 0)
  assert.match(cli('flash', '--case', 'jump', '--confirm-port', 'COM12').stderr, /exact serial port/)
  assert.match(cli('record', '--case', 'jump', '--result', 'pass').stderr, /before its MOD/)
  writeFileSync(archive, 'changed')
  assert.match(cli('flash', '--case', 'jump', '--confirm-port', 'COM6').stderr, /Archive changed/)
  assert.equal(load().cases[0].attempts.length, 0)
})

test('failed validation keeps the case open and requires explicit retry', (t) => {
  const { cli, start, load } = fixture(t, [{ id: 'jump', instruction: 'Open JUMP', xsa: 'demo.xsa' }])
  assert.equal(start().status, 0)
  const failed = cli('flash', '--case', 'jump', '--confirm-port', 'COM6')
  assert.equal(failed.status, 1, failed.stderr)
  assert.equal(JSON.parse(failed.stdout).status, 'failed')
  assert.match(load().cases[0].attempts[0].error, /Invalid XS archive atom/)
  assert.equal(load().cases[0].result, null)
  assert.match(cli('flash', '--case', 'jump', '--confirm-port', 'COM6').stderr, /--retry/)
  assert.equal(cli('record', '--case', 'jump', '--result', 'skip', '--note', 'Could not install').status, 0)
})

test('refuses competing writers to a report and does not overwrite it', (t) => {
  const { cli, start, load, report } = fixture(t, [{ id: 'screen', instruction: 'See display' }])
  assert.equal(start().status, 0)
  writeFileSync(`${report}.lock`, '')
  assert.match(cli('record', '--case', 'screen', '--result', 'pass').stderr, /Report is in use/)
  assert.equal(load().cases[0].result, null)
})

test('rejects duplicate case IDs before creating a report', (t) => {
  const { start, report } = fixture(t, Array(2).fill({ id: 'screen', instruction: 'See display' }))
  assert.match(start().stderr, /unique lowercase/)
  assert.equal(existsSync(report), false)
})

function archiveFixture(withEntry, hostApiVersion) {
  const atom = (type, ...payload) => {
    const header = Buffer.alloc(8)
    header.writeUInt32BE(header.length + payload.reduce((length, buffer) => length + buffer.length, 0))
    header.write(type, 4)
    return Buffer.concat([header, ...payload])
  }
  return atom(
    'XS_A',
    atom('VERS', Buffer.from([17, 9, 0, 0])),
    atom('SIGN', Buffer.alloc(16)),
    atom('NAME', Buffer.from('fixture\0')),
    atom('SYMB'),
    atom('IDEN'),
    atom('MAPS'),
    atom('MODS', ...(withEntry ? [atom('PATH', Buffer.from('miniapp\0')), atom('CODE', Buffer.from([1]))] : [])),
    atom(
      'RSRC',
      ...(hostApiVersion === undefined
        ? []
        : [atom('PATH', Buffer.from('stackchan-host-api.txt\0')), atom('DATA', Buffer.from(String(hostApiVersion)))]),
    ),
  )
}

function verifyInstall(t, sdk, hostApiVersion) {
  const { start, load, archive, report, cli } = fixture(
    t,
    [
      { id: 'jump', instruction: 'Open JUMP', xsa: 'demo.xsa' },
      { id: 'screen', instruction: 'See display' },
    ],
    sdk,
  )
  const bytes = archiveFixture(true, hostApiVersion)
  writeFileSync(archive, bytes)
  assert.equal(start().status, 0)

  function fakeEsptool(command, args) {
    assert.equal(command, 'esptool')
    assert.equal(args[1], 'COM6')
    const operation = args.find((arg) => ['read-flash', 'write-flash', 'verify-flash'].includes(arg))
    appendFileSync(process.env.FAKE_ESPTOOL_LOG, `${operation}\n`)
    if (operation === 'read-flash') {
      const table = Buffer.alloc(0xc00, 0xff)
      const partitions = [
        [0, 0, 0, 0x10000, 0xf90000, 'factory'],
        [32, 0x40, 1, 0xfa0000, 0x40000, 'xs'],
      ]
      for (const [position, type, subtype, offset, size, label] of partitions) {
        table.writeUInt16LE(0x50aa, position)
        table[position + 2] = type
        table[position + 3] = subtype
        table.writeUInt32LE(offset, position + 4)
        table.writeUInt32LE(size, position + 8)
        table.write(label, position + 12)
      }
      const header = Buffer.alloc(0x100)
      header.writeUInt32LE(0xabcd5432, 0x20)
      header.write(process.env.FAKE_ESPTOOL_FIRMWARE, 0x30)
      header.write('xs_esp32', 0x50)
      writeFileSync(args.at(-1), args.includes('0x8000') ? table : header)
    } else {
      assert.equal(args.at(-2), '0xfa0000')
      assert.equal(readFileSync(args.at(-1)).toString('hex'), process.env.FAKE_ESPTOOL_ARCHIVE)
    }
    return { status: 0 }
  }
  const preload = [
    "import assert from 'node:assert/strict';",
    "import cp from 'node:child_process';",
    "import {syncBuiltinESMExports} from 'node:module';",
    "import {appendFileSync, readFileSync, writeFileSync} from 'node:fs';",
    `cp.spawnSync = ${fakeEsptool.toString()}; syncBuiltinESMExports();`,
  ].join('\n')
  const log = `${report}.transport`
  const flashed = spawnSync(
    process.execPath,
    [
      '--import',
      `data:text/javascript,${encodeURIComponent(preload)}`,
      script,
      'flash',
      '--report',
      report,
      '--case',
      'jump',
      '--confirm-port',
      'COM6',
    ],
    {
      encoding: 'utf8',
      env: {
        ...process.env,
        FAKE_ESPTOOL_LOG: log,
        FAKE_ESPTOOL_ARCHIVE: bytes.toString('hex'),
        FAKE_ESPTOOL_FIRMWARE: hostApiVersion === undefined ? sdk : `${sdk}+stackchan.${hostApiVersion}`,
      },
    },
  )
  assert.equal(flashed.status, 0, flashed.stdout + flashed.stderr)
  assert.deepEqual(readFileSync(log, 'utf8').trim().split('\n'), [
    'read-flash',
    'read-flash',
    'write-flash',
    'verify-flash',
  ])
  const attempt = load().cases[0].attempts.at(-1)
  assert.equal(attempt.status, 'verified')
  assert.equal(attempt.firmware.moddableVersion, sdk)
  assert.equal(attempt.firmware.hostApiVersion, hostApiVersion ?? 0)
  assert.equal(JSON.parse(cli('next').stdout).next.id, 'jump')
  assert.equal(cli('record', '--case', 'jump', '--result', 'pass').status, 0)
  assert.equal(JSON.parse(cli('next').stdout).next.id, 'screen')
}

test('installs the pinned archive through the serial adapter and advances only after a result', (t) => {
  verifyInstall(t, '10.1.1')
})

test('installs and verifies a MOD for SDK 10.5.0 and Host API 9', (t) => {
  verifyInstall(t, '10.5.0', 9)
})

test('rejects a report that claims a pass without a verified install', (t) => {
  const { cli, start, load, report } = fixture(t, [{ id: 'jump', instruction: 'Open JUMP', xsa: 'demo.xsa' }])
  assert.equal(start().status, 0)
  const malformed = load()
  malformed.cases[0].result = { status: 'pass', note: 'incorrect' }
  writeFileSync(report, JSON.stringify(malformed))
  assert.match(cli('status').stderr, /invalid hardware test report/)
})

test('retains the earlier failure when a flash is retried', (t) => {
  const { cli, start, load } = fixture(t, [{ id: 'jump', instruction: 'Open JUMP', xsa: 'demo.xsa' }])
  assert.equal(start().status, 0)
  assert.equal(cli('flash', '--case', 'jump', '--confirm-port', 'COM6').status, 1)
  const [first] = load().cases[0].attempts
  assert.equal(first.status, 'failed')
  assert.equal(cli('flash', '--case', 'jump', '--confirm-port', 'COM6', '--retry').status, 1)
  const attempts = load().cases[0].attempts
  assert.equal(attempts.length, 2)
  assert.deepEqual(attempts[0], first)
})

test('refuses an otherwise recognizable archive with no entry module', (t) => {
  const { cli, start, load, archive } = fixture(t, [{ id: 'jump', instruction: 'Open JUMP', xsa: 'demo.xsa' }])
  writeFileSync(archive, archiveFixture(false))
  assert.equal(start().status, 0)
  assert.equal(cli('flash', '--case', 'jump', '--confirm-port', 'COM6').status, 1)
  assert.match(load().cases[0].attempts[0].error, /no Stack-chan MOD entry module/)
})

test('does not trust a verified label without install evidence', (t) => {
  const { cli, start, load, report } = fixture(t, [{ id: 'jump', instruction: 'Open JUMP', xsa: 'demo.xsa' }])
  assert.equal(start().status, 0)
  const malformed = load()
  malformed.cases[0].attempts = [{ status: 'verified', startedAt: new Date().toISOString() }]
  writeFileSync(report, JSON.stringify(malformed))
  assert.match(cli('record', '--case', 'jump', '--result', 'pass').stderr, /invalid hardware test report/)
})

test('rejects a high-bit module atom instead of treating it as ASCII PATH', (t) => {
  const { cli, start, load, archive } = fixture(t, [{ id: 'jump', instruction: 'Open JUMP', xsa: 'demo.xsa' }])
  const bytes = archiveFixture(true)
  bytes[bytes.indexOf('PATH')] |= 128
  writeFileSync(archive, bytes)
  assert.equal(start().status, 0)
  assert.equal(cli('flash', '--case', 'jump', '--confirm-port', 'COM6').status, 1)
  assert.match(load().cases[0].attempts[0].error, /Invalid XS archive atom: expected PATH/)
})
