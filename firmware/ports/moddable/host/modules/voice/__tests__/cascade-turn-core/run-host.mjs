import { spawn } from 'node:child_process'
import { mkdtempSync, rmSync } from 'node:fs'
import { tmpdir } from 'node:os'
import { join, resolve } from 'node:path'
import { setTimeout as wait } from 'node:timers/promises'
import { startXsbugServer } from '../../../../../scripts/lib/xsbug-log-server.js'

const [host, archive] = process.argv.slice(2)
if (!host || !archive || !process.env.MODDABLE) throw new Error('Set MODDABLE and supply a debug mc.so and a MOD .xsa')
const directory = mkdtempSync(join(tmpdir(), 'stackchan-voice-simulator-'))
const server = startXsbugServer(join(directory, 'xsbug.log'))
const port = await server.ready
const child = spawn(
  'dbus-run-session',
  ['--', 'xvfb-run', '-a', join(process.env.MODDABLE, 'build/bin/lin/release/mcsim'), resolve(host), resolve(archive)],
  {
    detached: true,
    stdio: 'ignore',
    env: { ...process.env, XSBUG_HOST: '127.0.0.1', XSBUG_PORT: String(port), XDG_CONFIG_HOME: directory },
  },
)
try {
  await new Promise((resolveStart, reject) => {
    child.once('spawn', resolveStart)
    child.once('error', reject)
  })
  const end = Date.now() + 30000
  while (Date.now() < end) {
    if (server.getLog().includes('normal host conversation: passed')) {
      console.log('Normal host ran the installed conversation MOD')
      break
    }
    if (child.exitCode !== null || /normal host conversation: failed|XS abort/.test(server.getLog())) break
    await wait(100)
  }
  if (!server.getLog().includes('normal host conversation: passed'))
    throw new Error(
      server
        .getLog()
        .match(/<log[^>]*>[^<]*/g)
        ?.slice(-8)
        .join('\n') || 'Simulator did not report completion',
    )
} finally {
  if (child.pid) {
    try {
      process.kill(-child.pid, 'SIGTERM')
    } catch {
      child.kill('SIGTERM')
    }
  }
  await server.close()
  rmSync(directory, { recursive: true, force: true })
}
