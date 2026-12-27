import { createHash, randomUUID } from 'node:crypto'
import { closeSync, mkdirSync, mkdtempSync, openSync, readFileSync, renameSync, rmSync, writeFileSync } from 'node:fs'
import { tmpdir } from 'node:os'
import { dirname, extname, isAbsolute, join, resolve } from 'node:path'
import { createInterface } from 'node:readline/promises'
import { parseArgs } from 'node:util'
import { installModArchive } from './lib/mod-flash.mjs'

const help = [
  'npm run test:hardware -- run --plan <plan.json> --report <report.json> --port <serial-port>',
  'npm run test:hardware -- run --report <report.json>   (resume)',
  'npm run test:hardware -- start --plan <plan.json> --report <report.json> --port <serial-port>',
  'npm run test:hardware -- next --report <report.json>',
  'npm run test:hardware -- flash --report <report.json> --case <id> --confirm-port <serial-port> [--retry]',
  'npm run test:hardware -- record --report <report.json> --case <id> --result pass|fail|skip [--note <text>]',
  'npm run test:hardware -- status --report <report.json>',
].join('\n')

const options = {
  plan: { type: 'string' },
  report: { type: 'string' },
  port: { type: 'string' },
  case: { type: 'string' },
  result: { type: 'string' },
  note: { type: 'string' },
  'confirm-port': { type: 'string' },
  retry: { type: 'boolean' },
  help: { type: 'boolean', short: 'h' },
}

const allowed = {
  run: ['plan', 'report', 'port'],
  start: ['plan', 'report', 'port'],
  next: ['report'],
  flash: ['report', 'case', 'confirm-port', 'retry'],
  record: ['report', 'case', 'result', 'note'],
  status: ['report'],
}
const results = ['pass', 'fail', 'skip']
const now = () => new Date().toISOString()
const validId = (id) => typeof id === 'string' && /^[a-z0-9][a-z0-9_-]{0,63}$/u.test(id)
const validPort = (port) => typeof port === 'string' && /^(?:COM[1-9][0-9]*|\/dev\/[a-zA-Z0-9_./:-]+)$/u.test(port)
const json = (path) => JSON.parse(readFileSync(path, 'utf8').replace(/^\uFEFF/u, ''))
const digest = (bytes) => createHash('sha256').update(bytes).digest('hex')
const print = (value) => console.log(JSON.stringify(value))
const lastInstall = (entry) => entry.attempts.at(-1) ?? null
const current = (report) => report.cases.find((entry) => entry.result === null) ?? null

function archiveBytes(path) {
  if (extname(path) !== '.xsa') throw new Error('MOD archive must have the .xsa suffix')
  const bytes = readFileSync(path)
  if (bytes.length === 0) throw new Error('MOD archive must not be empty')
  return bytes
}

function assertLoadableArchive(bytes) {
  const atom = (offset, limit, type) => {
    if (limit - offset < 8) throw new Error('Truncated XS archive atom')
    const size = bytes.readUInt32BE(offset)
    const found = bytes.toString('latin1', offset + 4, offset + 8)
    if (size < 8 || size > limit - offset || (type && found !== type)) {
      throw new Error(`Invalid XS archive atom: expected ${type ?? 'a bounded atom'}`)
    }
    return { start: offset + 8, end: offset + size }
  }
  if (atom(0, bytes.length, 'XS_A').end !== bytes.length) throw new Error('Invalid XS archive size')
  let offset = 8
  for (const type of ['VERS', 'SIGN', 'NAME', 'SYMB', 'IDEN', 'MAPS']) offset = atom(offset, bytes.length, type).end
  const modules = atom(offset, bytes.length, 'MODS')
  const resources = atom(modules.end, bytes.length, 'RSRC')
  if (resources.end !== bytes.length) throw new Error('Unexpected bytes after XS archive resources')
  let hasEntry = false
  for (let offset = modules.start; offset < modules.end; ) {
    const path = atom(offset, modules.end, 'PATH')
    const code = atom(path.end, modules.end, 'CODE')
    const name = bytes.toString('utf8', path.start, path.end - 1)
    if (code.start === code.end || path.start === path.end || bytes[path.end - 1] !== 0 || name.includes('\0')) {
      throw new Error('Invalid XS archive module')
    }
    if (['mod', 'miniapp', 'mod/config'].includes(name)) hasEntry = true
    offset = code.end
  }
  if (!hasEntry) throw new Error('XS archive has no Stack-chan MOD entry module')
}

function makeReport(planPath, port) {
  if (!validPort(port)) throw new Error('Pass an explicit --port (COM6 or /dev/ttyACM0, for example)')
  const plan = json(planPath)
  if (!Array.isArray(plan?.cases) || plan.cases.length === 0)
    throw new Error('Plan must contain a non-empty cases array')
  const ids = new Set()
  const cases = plan.cases.map((entry) => {
    if (!validId(entry?.id) || ids.has(entry.id)) throw new Error('Case IDs must be unique lowercase identifiers')
    if (typeof entry.instruction !== 'string' || !entry.instruction.trim())
      throw new Error('Case instruction is required')
    ids.add(entry.id)
    let archive = null
    if (entry.xsa !== undefined) {
      if (typeof entry.xsa !== 'string' || !entry.xsa) throw new Error('xsa must be a non-empty path')
      const path = resolve(dirname(resolve(planPath)), entry.xsa)
      archive = { path, sha256: digest(archiveBytes(path)) }
    }
    return { id: entry.id, instruction: entry.instruction, archive, attempts: [], result: null }
  })
  if (typeof plan.sdk !== 'string' || !/^\d+\.\d+\.\d+$/u.test(plan.sdk)) {
    throw new Error('Plan must specify the expected Moddable SDK version, such as "10.1.1"')
  }
  return { schemaVersion: 1, port, sdk: plan.sdk, startedAt: now(), cases }
}

function isValidAttempt(attempt, sdk) {
  const isTime = (value) => typeof value === 'string' && Number.isFinite(Date.parse(value))
  if (!isTime(attempt?.startedAt)) return false
  if (attempt.status === 'attempted') return true
  if (!isTime(attempt.finishedAt)) return false
  if (attempt.status === 'failed') return typeof attempt.error === 'string'
  return (
    attempt.status === 'verified' &&
    attempt.firmware?.projectName === 'xs_esp32' &&
    typeof attempt.firmware.version === 'string' &&
    attempt.firmware.version.length > 0 &&
    attempt.firmware.moddableVersion === sdk &&
    Number.isSafeInteger(attempt.firmware.hostApiVersion) &&
    Number.isSafeInteger(attempt.partition?.offset) &&
    attempt.partition.offset >= 0 &&
    Number.isSafeInteger(attempt.partition?.size) &&
    attempt.partition.size > 0
  )
}

function loadReport(path) {
  const report = json(path)
  if (
    report?.schemaVersion !== 1 ||
    !validPort(report.port) ||
    typeof report.sdk !== 'string' ||
    !/^\d+\.\d+\.\d+$/u.test(report.sdk) ||
    !Array.isArray(report.cases) ||
    report.cases.length === 0 ||
    report.cases.some(
      (entry) =>
        !validId(entry?.id) ||
        typeof entry.instruction !== 'string' ||
        (entry.archive !== null &&
          (typeof entry.archive?.path !== 'string' ||
            !isAbsolute(entry.archive.path) ||
            !/^[a-f0-9]{64}$/u.test(entry.archive.sha256))) ||
        (entry.result !== null && !results.includes(entry.result?.status)) ||
        !Array.isArray(entry.attempts) ||
        entry.attempts.some((attempt) => !isValidAttempt(attempt, report.sdk)) ||
        (!entry.archive && entry.attempts.length !== 0) ||
        (entry.archive && entry.result?.status === 'pass' && lastInstall(entry)?.status !== 'verified'),
    ) ||
    new Set(report.cases.map((entry) => entry.id)).size !== report.cases.length
  ) {
    throw new Error('Unsupported or invalid hardware test report')
  }
  return report
}

function save(path, report) {
  const temp = `${path}.${randomUUID()}.tmp`
  try {
    writeFileSync(temp, `${JSON.stringify(report, null, 2)}\n`, { flag: 'wx', mode: 0o600 })
    renameSync(temp, path)
  } finally {
    rmSync(temp, { force: true })
  }
}

function withLock(path, run) {
  const lock = `${path}.lock`
  let fd
  try {
    fd = openSync(lock, 'wx', 0o600)
  } catch (error) {
    if (error.code === 'EEXIST') throw new Error(`Report is in use: ${lock}`)
    throw error
  }
  try {
    return run()
  } finally {
    closeSync(fd)
    rmSync(lock)
  }
}

function start(path, plan, port) {
  const report = makeReport(plan, port)
  mkdirSync(dirname(path), { recursive: true })
  withLock(path, () => writeFileSync(path, `${JSON.stringify(report, null, 2)}\n`, { flag: 'wx', mode: 0o600 }))
}

function step(path, id, action) {
  return withLock(path, () => {
    const report = loadReport(path)
    const entry = current(report)
    if (!entry || entry.id !== id) throw new Error(`Case is not next: ${id}`)
    return action(report, entry)
  })
}

function record(path, id, status, note = '') {
  if (!results.includes(status)) throw new Error('Result must be pass, fail, or skip')
  step(path, id, (report, entry) => {
    if (status === 'pass' && entry.archive && lastInstall(entry)?.status !== 'verified') {
      throw new Error('Cannot pass a case before its MOD is installed and verified')
    }
    entry.result = { status, note, recordedAt: now() }
    save(path, report)
  })
}

function flash(path, id, confirmedPort, retry) {
  return step(path, id, (report, entry) => {
    if (confirmedPort !== report.port) throw new Error('Confirm the exact serial port before overwriting the MOD')
    if (!entry.archive) throw new Error('This case does not install a MOD')
    if (lastInstall(entry)?.status === 'verified') throw new Error('MOD already installed and verified for this case')
    if (lastInstall(entry) && !retry)
      throw new Error('Previous flash did not finish; check the device before using --retry')
    const bytes = archiveBytes(entry.archive.path)
    if (entry.archive.sha256 !== digest(bytes)) throw new Error('Archive changed since this run started')
    const directory = mkdtempSync(join(tmpdir(), 'stackchan-hardware-'))
    try {
      const archivePath = join(directory, 'test.xsa')
      writeFileSync(archivePath, bytes, { flag: 'wx' })
      const startedAt = now()
      const attempt = { status: 'attempted', startedAt }
      entry.attempts.push(attempt)
      save(path, report)
      try {
        assertLoadableArchive(bytes)
        const { firmware, partition } = installModArchive({
          archivePath,
          port: report.port,
          expectedFirmwareVersion: report.sdk,
          temporaryDirectory: directory,
        })
        Object.assign(attempt, { status: 'verified', finishedAt: now(), firmware, partition })
      } catch (error) {
        Object.assign(attempt, { status: 'failed', finishedAt: now(), error: error.message })
      }
      save(path, report)
      return attempt
    } finally {
      rmSync(directory, { recursive: true, force: true })
    }
  })
}

const tally = (report) => {
  const counts = { pass: 0, fail: 0, skip: 0, pending: 0 }
  for (const entry of report.cases) counts[entry.result?.status ?? 'pending']++
  return counts
}

async function interactive(path) {
  if (!process.stdin.isTTY) throw new Error('Use start, next, flash and record without an interactive terminal')
  const openTerminal = () => createInterface({ input: process.stdin, output: process.stdout })
  let terminal = openTerminal()
  try {
    for (;;) {
      const report = loadReport(path)
      const entry = current(report)
      if (!entry) {
        print(tally(report))
        return tally(report).fail ? 1 : 0
      }
      console.log(`\n[${entry.id}] ${entry.instruction}`)
      if (entry.archive && lastInstall(entry)?.status !== 'verified') {
        console.log(`Archive: ${entry.archive.path}`)
        if (lastInstall(entry))
          console.log(`Previous install did not finish: ${lastInstall(entry).error ?? lastInstall(entry).status}`)
        const answer = (
          await terminal.question(`Type ${report.port} to overwrite its MOD, f=fail, s=skip, q=save and exit: `)
        ).trim()
        if (answer === 'q') return 2
        if (answer === 's' || answer === 'f') {
          record(path, entry.id, answer === 's' ? 'skip' : 'fail', await terminal.question('Note (optional): '))
          continue
        }
        if (answer !== report.port) continue
        // Let Ctrl+C reach both the runner and esptool while the synchronous install is active.
        terminal.close()
        const install = flash(path, entry.id, answer, lastInstall(entry) !== null)
        terminal = openTerminal()
        if (install.status !== 'verified') {
          console.error(install.error)
          console.log('Inspect the device. Retry, fail, skip, or exit; no test result was recorded.')
          continue
        }
        console.log('MOD installed and verified. Now perform the check above.')
      }
      const answer = (await terminal.question('p=pass, f=fail, s=skip, q=save and exit: ')).trim()
      if (answer === 'q') return 2
      const status = { p: 'pass', f: 'fail', s: 'skip' }[answer]
      if (!results.includes(status)) continue
      record(path, entry.id, status, await terminal.question('Note (optional): '))
    }
  } finally {
    terminal.close()
  }
}

async function main() {
  const { values, positionals } = parseArgs({ options, allowPositionals: true })
  const [command] = positionals
  if (values.help || !command) {
    console.log(help)
    return 0
  }
  if (
    positionals.length !== 1 ||
    !Object.hasOwn(allowed, command) ||
    Object.keys(values).some((key) => !allowed[command].includes(key))
  ) {
    throw new Error(help)
  }
  if (!values.report) throw new Error('--report is required')
  const path = resolve(values.report)
  if (command === 'start' || command === 'run') {
    if (command === 'run' && !process.stdin.isTTY)
      throw new Error('Use start, next, flash and record without an interactive terminal')
    if (command === 'start' || values.plan || values.port) {
      if (!values.plan || !values.port) throw new Error('--plan and --port are required to start a run')
      start(path, values.plan, values.port)
    }
    if (command === 'run') return interactive(path)
    print({ report: path })
  } else if (command === 'next') {
    const report = loadReport(path)
    print({ port: report.port, sdk: report.sdk, next: current(report), counts: tally(report) })
  } else if (command === 'status') {
    const report = loadReport(path)
    print({ ...report, counts: tally(report) })
  } else if (command === 'record') {
    record(path, values.case, values.result, values.note)
  } else if (command === 'flash') {
    const install = flash(path, values.case, values['confirm-port'], values.retry)
    print(install)
    return install.status === 'verified' ? 0 : 1
  }
  return 0
}

try {
  process.exitCode = await main()
} catch (error) {
  console.error(error.message)
  process.exitCode = 2
}
