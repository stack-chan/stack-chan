import { execFileSync } from 'node:child_process'
import { mkdtempSync, mkdirSync, writeFileSync, copyFileSync, rmSync } from 'node:fs'
import { registerHooks } from 'node:module'
import { tmpdir } from 'node:os'
import { join } from 'node:path'
import { pathToFileURL } from 'node:url'

const tmp = mkdtempSync(join(tmpdir(), 'original-input-'))
try {
  const prefix = 'firmware/host/modules/input'
  const folder = join(tmp, prefix)
  mkdirSync(folder, {recursive:true})
  const modules = ['imu', 'touch-panel', 'imu-motion', 'touch-panel-gesture', 'input-event']
  for (const name of modules) {
    const path = prefix + '/' + name + '.ts'
    writeFileSync(join(tmp, path), execFileSync('git', ['show', 'c8fc50f1:' + path]))
  }
  execFileSync('git', ['apply', join(import.meta.dirname, 'original/samples.patch')], {cwd:tmp})
  writeFileSync(join(tmp,'package.json'), '{"type":"module"}')
  copyFileSync(join(import.meta.dirname, 'original/mod.js'), join(tmp, 'mod.js'))
  const callbacks = new Map()
  globalThis.clock = {ticks:0}
  globalThis.timer = {
    repeat(fn, ms) { callbacks.set(ms, fn); return ms },
    clear(ms) { callbacks.delete(ms) },
    set(fn, ms) { callbacks.set(ms, fn) },
  }
  globalThis.trace = line => process.stdout.write(line)
  registerHooks({ resolve(name, context, next) {
    if (modules.includes(name)) return {shortCircuit:true,url:pathToFileURL(join(folder,name+'.ts')).href}
    if (['time','timer'].includes(name))
      return {shortCircuit:true,url:'data:text/javascript,export default globalThis.' + (name === 'time' ? 'clock' : 'timer')}
    return next(name, context)
  }})
  const {default:Panel} = await import('touch-panel')
  const {default:IMU} = await import('imu')
  const panel = new Panel(class { sample() { return clock.ticks === 100 ? [3,0,0] : [0,0,0] } })
  const imu = new IMU(class { sample() { return {accelerometer:{x:0,y:0,z:-9.8}} } })
  panel.start()
  const {onContextCreated} = await import(pathToFileURL(join(tmp, 'mod.js')))
  onContextCreated({input:{touchPanel:panel,imu}})
  for (clock.ticks = 100; clock.ticks <= 300; clock.ticks += 50) {
    callbacks.get(50)()
    if (clock.ticks % 100 === 0) callbacks.get(100)()
  }
  callbacks.get(60000)()
} finally {
  rmSync(tmp, {recursive:true, force:true})
}
