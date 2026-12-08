#!/usr/bin/env node
import { spawnSync } from 'node:child_process'
import { copyFileSync, existsSync, mkdirSync, mkdtempSync, readdirSync, readFileSync, rmSync, writeFileSync } from 'node:fs'
import { tmpdir } from 'node:os'
import path from 'node:path'
import { fileURLToPath } from 'node:url'
import { checkImports } from './public-api.mjs'
import { archiveModHostApiVersion, STACKCHAN_HOST_API_VERSION } from './sdk/host/app/mod-host-api.js'

const sdk = fileURLToPath(new URL('./sdk/', import.meta.url))
const sources = /\.(?:tsx?|jsx?|mjs|mts|cts|cjs)$/
const excluded = new Set(['.git', 'dist', 'node_modules'])

function checkProject(root, directory = root) {
  for (const entry of readdirSync(directory, { withFileTypes: true })) {
    const item = path.join(directory, entry.name)
    if (entry.isDirectory() && !excluded.has(entry.name)) checkProject(root, item)
    if (!entry.isFile() || !sources.test(entry.name) || /\.d\.(?:[cm]?ts)$/.test(entry.name)) continue
    const diagnostics = checkImports(path.relative(root, item), readFileSync(item, 'utf8'))
    if (diagnostics.length) throw Error(diagnostics.join('\n'))
  }
}

function build(input) {
  const project = path.dirname(input)
  checkProject(project)
  const bundled = fileURLToPath(new URL('./compiler/', import.meta.url))
  const compilerBin = path.join(bundled, 'build/bin/lin/release')
  const hasBundledCompiler = existsSync(path.join(compilerBin, 'mcrun'))
  const moddable = hasBundledCompiler ? bundled : process.env.MODDABLE
  if (!moddable || readFileSync(path.join(moddable, 'tools/VERSION'), 'utf8').trim() !== '10.1.1') {
    throw Error('Set MODDABLE to the Moddable SDK 10.1.1 used by your host.')
  }
  const work = mkdtempSync(path.join(tmpdir(), 'stackchan-mod-'))
  try {
    const name = path.basename(project)
    const dir = path.join(work, name)
    mkdirSync(dir)
    const manifest = path.join(dir, 'manifest.json')
    writeFileSync(manifest, JSON.stringify({ include: [path.join(sdk, 'typings/mod/manifest.json'), input] }))
    const env = { ...process.env, MODDABLE: moddable }
    if (hasBundledCompiler) env.PATH = `${compilerBin}${path.delimiter}${env.PATH ?? ''}`
    for (const key of ['IDF_PATH', 'IDF_TOOLS_PATH', 'IDF_PYTHON_ENV_PATH', 'ESP_BASE']) delete env[key]
    const result = spawnSync(hasBundledCompiler ? path.join(compilerBin, 'mcrun') : 'mcrun', ['-m', '-p', 'esp32/m5stack_cores3', '-t', 'build', '-o', work, manifest], {
      stdio: 'inherit', env,
    })
    if (result.error) throw result.error
    if (result.status !== 0) throw Error(`mcrun failed (${result.status ?? result.signal})`)
    const archive = path.join(work, 'bin/esp32/release', name, `${name}.xsa`)
    const marker = archiveModHostApiVersion(readFileSync(archive))
    if (marker.status !== 'declared' || marker.version !== STACKCHAN_HOST_API_VERSION) {
      throw Error(`Archive does not declare host API ${STACKCHAN_HOST_API_VERSION}`)
    }
    const out = path.join(project, 'dist', `${name}.xsa`)
    mkdirSync(path.dirname(out), { recursive: true })
    copyFileSync(archive, out)
    console.log(out)
  } finally {
    rmSync(work, { recursive: true, force: true })
  }
}

try {
  const [, , command, manifest = 'manifest.json', ...extra] = process.argv
  if (command !== 'build' || extra.length) throw Error('Usage: stackchan-mod build [manifest.json]')
  const input = path.resolve(manifest)
  if (!existsSync(input)) throw Error(`Manifest not found: ${input}`)
  build(input)
} catch (error) {
  console.error(error.message)
  process.exitCode = 1
}
