import { spawnSync } from 'node:child_process'
import { cpSync, existsSync, lstatSync, mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from 'node:fs'
import { tmpdir } from 'node:os'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

const tool = fileURLToPath(new URL('.', import.meta.url))
const firmware = path.resolve(tool, '../..')
const destination = path.resolve(process.argv[2] ?? '.')
const portable = process.argv[3] === '--bundle-linux-x64'
if (process.argv.length > 3 && !portable) throw Error('Expected --bundle-linux-x64')
const stage = mkdtempSync(path.join(tmpdir(), 'stackchan-mod-sdk-'))
try {
  for (const file of ['package.json', 'cli.mjs', 'public-api.mjs']) cpSync(path.join(tool, file), path.join(stage, file))
  for (const dir of ['typings', 'host/app', 'host/modules']) {
    cpSync(path.join(firmware, dir), path.join(stage, 'sdk', dir), {
      recursive: true,
      filter: (source) => {
        const entry = lstatSync(source)
        const name = path.basename(source)
        if (entry.isDirectory()) return !['__tests__', 'node_modules', 'dist'].includes(name) && !name.startsWith('.')
        return entry.isFile() && !/\.test\.[cm]?[jt]s$/.test(name)
          && (/\.(?:ts|js|mjs)$/.test(name) || /^manifest.*\.json$/.test(name) || name === 'stackchan-host-api.txt')
      },
    })
  }
  cpSync(path.resolve(firmware, '../../../LICENSE'), path.join(stage, 'LICENSE'))
  if (portable) {
    const source = process.env.MODDABLE
    if (process.platform !== 'linux' || process.arch !== 'x64' || !source
      || readFileSync(path.join(source, 'tools/VERSION'), 'utf8').trim() !== '10.5.0') {
      throw Error('Bundle generation needs Linux x64 and a prepared Moddable 10.5.0 SDK.')
    }
    const files = [
      'examples/manifest_mod.json', 'examples/manifest_typings.json', 'typings', 'tools/VERSION', 'tools/mcrun/make.esp32.mk',
      'licenses/NOTICE', 'licenses/gpl-3.0.txt', 'licenses/lgpl-3.0.txt', 'licenses/readme.md',
      ...['mcrun', 'tools', 'xsc', 'xsl', 'mcrez', 'png2bmp', 'compressbmf', 'image2cs', 'buildclut',
        'rle4encode', 'colorcellencode', 'wav2maud', 'bles2gatt'].map((name) => `build/bin/lin/release/${name}`),
    ]
    for (const file of files) {
      const from = path.join(source, file)
      if (!existsSync(from)) throw Error(`Missing Moddable build input: ${file}`)
      const to = path.join(stage, 'compiler', file)
      mkdirSync(path.dirname(to), { recursive: true })
      cpSync(from, to, { recursive: true })
    }
    const meta = path.join(stage, 'package.json')
    const pkg = JSON.parse(readFileSync(meta, 'utf8'))
    pkg.files.push('compiler')
    pkg.os = ['linux']
    pkg.cpu = ['x64']
    writeFileSync(meta, JSON.stringify(pkg, null, 2))
  }
  mkdirSync(destination, { recursive: true })
  const npm = process.env.npm_execpath
  const result = npm
    ? spawnSync(process.execPath, [npm, 'pack', '--pack-destination', destination], { cwd: stage, stdio: 'inherit' })
    : spawnSync('npm', ['pack', '--pack-destination', destination], { cwd: stage, stdio: 'inherit' })
  if (result.error) throw result.error
  if (result.status !== 0) throw Error('npm pack failed')
} finally {
  rmSync(stage, { recursive: true, force: true })
}
