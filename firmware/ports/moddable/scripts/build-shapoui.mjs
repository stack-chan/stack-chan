import { execFileSync } from 'node:child_process'
import { readFileSync } from 'node:fs'
import { resolve } from 'node:path'

const idf = resolve('../esp_idf')
const gfx = resolve(idf, '.shapo-gfx')
const expression = resolve(idf, 'components/expression')
const pin = readFileSync(resolve(idf, 'shapo-gfx.rev'), 'utf8').trim().split(/\s/)[0]
if (execFileSync('git', ['-C', gfx, 'rev-parse', 'HEAD'], { encoding: 'utf8' }).trim() !== pin)
  throw new Error('Use the ShapoGFX revision pinned by esp_idf/shapo-gfx.rev')

// Extend include flags only for C++ objects. The host WebRTC manifest owns C_FLAGS.
process.env.C_INCLUDES = `${process.env.C_INCLUDES ?? ''} $(if $(filter %.cpp,$<),$(SHAPOUI_FLAGS))`
process.env.SHAPOUI_FLAGS = [
  '-std=gnu++20',
  '-fno-rtti',
  '-fno-exceptions',
  `-I${resolve('../../abi/include')}`,
  `-I${expression}/include`,
  `-I${idf}/main`,
  `-I${gfx}/include`,
  `-I${gfx}/src`,
  `-Wa,-I${expression}`,
  '-DSTACKCHAN_SHAPOGFX_UI=1',
  '-DSHAPOGFX_FORMAT_RGB565=1',
  '-DSHAPOGFX_FORMAT_RGB565_SWAPPED=0',
  '-DSHAPOGFX_FORMAT_GRAY1=0',
  '-DSHAPOGFX_FORMAT_RGB444=0',
  '-DSHAPOGFX_FORMAT_ARGB4444=0',
  '-DSHAPOGFX2D_LVGL_FONT=0',
  '-DSHAPOGFX2D_TRANSFORM=0',
  '-DSHAPOGFX2D_ANTIALIAS=0',
  '-DSHAPOGFX2D_RIG=0',
  '-DSHAPOGFX2D_TEXT_EFFECT=0',
].join(' ')
const viewport = process.argv[2] === 'viewport'
const parts = process.argv[2] === 'parts'
const host = process.argv[2] === 'host'
const region = process.argv[2] === 'region'
process.argv.splice(
  2,
  process.argv.length,
  '-m',
  '-p',
  'esp32/m5stack_cores3',
  '-t',
  'build',
  host
    ? 'host/app/manifest_shapoui.json'
    : viewport
      ? 'benchmarks/shapoui/xs/viewport.json'
      : parts
        ? 'benchmarks/shapoui/xs/parts.json'
        : region
          ? 'benchmarks/shapoui/xs/region.json'
          : 'benchmarks/shapoui/xs/manifest.json',
)
await import('./run-mcconfig.mjs')
