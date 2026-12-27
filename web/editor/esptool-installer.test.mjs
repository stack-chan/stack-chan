import assert from 'node:assert/strict'
import { readFileSync } from 'node:fs'
import { test } from 'node:test'
import { firmwareDescriptorVersion } from '../../firmware/ports/moddable/scripts/lib/moddable-version.mjs'
import { inspectDeploymentCompatibility } from './capabilities.mjs'
import {
  bytesToBinaryString,
  DEVICE_OPERATION_STATUS,
  equalBytes,
  findAppPartition,
  findXsPartition,
  installModToDevice,
  PARTITION_TABLE_OFFSET,
  parseEspAppDescriptor,
  parsePartitionTable,
  removeModFromDevice,
  xsArchiveByteLength,
} from './esptool-installer.mjs'
import { xsArchiveVersion } from './mod-builder.mjs'

// Build a synthetic ESP-IDF partition table image.
function makePartitionTable(entries) {
  const buf = new Uint8Array(0xc00).fill(0xff)
  const view = new DataView(buf.buffer)
  entries.forEach((e, i) => {
    const pos = i * 32
    view.setUint16(pos, 0x50aa, true)
    view.setUint8(pos + 2, e.type)
    view.setUint8(pos + 3, e.subtype)
    view.setUint32(pos + 4, e.offset, true)
    view.setUint32(pos + 8, e.size, true)
    for (let c = 0; c < 16; c++) view.setUint8(pos + 12 + c, 0) // real tables zero-pad the label
    for (let c = 0; c < e.label.length && c < 15; c++) view.setUint8(pos + 12 + c, e.label.charCodeAt(c))
  })
  // md5 terminator row (magic 0xEBEB) so parsing stops
  view.setUint16(entries.length * 32, 0xebeb, true)
  return buf
}

const CORES3_TABLE = makePartitionTable([
  { type: 0x01, subtype: 0x02, offset: 0x9000, size: 0x6000, label: 'nvs' },
  { type: 0x01, subtype: 0x01, offset: 0xf000, size: 0x1000, label: 'phy_init' },
  { type: 0x00, subtype: 0x00, offset: 0x10000, size: 0xf90000, label: 'factory' },
  { type: 0x40, subtype: 0x01, offset: 0xfa0000, size: 0x40000, label: 'xs' },
  { type: 0x01, subtype: 0x82, offset: 0xfe0000, size: 0x10000, label: 'storage' },
])

function makeAppHeader(version = '8.3.1+stackchan.1', projectName = 'xs_esp32') {
  const bytes = new Uint8Array(256)
  const view = new DataView(bytes.buffer)
  view.setUint32(0x20, 0xabcd5432, true)
  bytes.set(new TextEncoder().encode(version), 0x30)
  bytes.set(new TextEncoder().encode(projectName), 0x50)
  return bytes
}

function makeArchive(size = 32) {
  const archive = new Uint8Array(size)
  new DataView(archive.buffer).setUint32(0, size, false)
  archive.set([0x58, 0x53, 0x5f, 0x41], 4)
  if (size >= 16) {
    new DataView(archive.buffer).setUint32(8, size - 8, false)
    archive.set(new TextEncoder().encode('PAD '), 12)
  }
  return archive
}

test('parsePartitionTable reads all entries and stops at the terminator', () => {
  const parts = parsePartitionTable(CORES3_TABLE)
  assert.equal(parts.length, 5)
  assert.equal(parts[3].label, 'xs')
  assert.equal(parts[3].type, 0x40)
})

test('findXsPartition locates the mod partition by type/subtype', () => {
  const xs = findXsPartition(parsePartitionTable(CORES3_TABLE))
  assert.equal(xs.offset, 0xfa0000)
  assert.equal(xs.size, 0x40000)
})

test('reads the factory app descriptor used for firmware/XS compatibility checks', () => {
  assert.equal(findAppPartition(parsePartitionTable(CORES3_TABLE)).offset, 0x10000)
  assert.deepEqual(parseEspAppDescriptor(makeAppHeader()), {
    version: '8.3.1+stackchan.1',
    moddableVersion: '8.3.1',
    hostApiVersion: 1,
    projectName: 'xs_esp32',
  })
  assert.deepEqual(parseEspAppDescriptor(makeAppHeader('8.3.1')), {
    version: '8.3.1',
    moddableVersion: '8.3.1',
    hostApiVersion: 0,
    projectName: 'xs_esp32',
  })
  assert.equal(parseEspAppDescriptor(new Uint8Array(256)), null)
})

test('findXsPartition works for a different board layout (4MB)', () => {
  const table = makePartitionTable([
    { type: 0x00, subtype: 0x00, offset: 0x10000, size: 0x3a0000, label: 'factory' },
    { type: 0x40, subtype: 0x01, offset: 0x3c0000, size: 0x40000, label: 'xs' },
  ])
  assert.equal(findXsPartition(parsePartitionTable(table)).offset, 0x3c0000)
})

test('findXsPartition throws when there is no xs partition', () => {
  const table = makePartitionTable([{ type: 0x00, subtype: 0x00, offset: 0x10000, size: 0x100000, label: 'factory' }])
  assert.throws(() => findXsPartition(parsePartitionTable(table)), /xs パーティションが見つかりません/)
})

test('bytesToBinaryString preserves every byte value', () => {
  const bytes = Uint8Array.from({ length: 0x8000 + 257 }, (_, index) => index & 0xff)
  const s = bytesToBinaryString(bytes)
  assert.equal(s.length, bytes.length)
  assert.deepEqual(
    [...s].map((c) => c.charCodeAt(0)),
    [...bytes],
  )
})

test('installModToDevice returns cancellation without writing when preflight is rejected', async () => {
  const calls = []
  const fakeLoader = {
    transport: {
      async disconnect() {
        calls.push('disconnect')
      },
    },
    async main() {
      return 'ESP32-S3'
    },
    async readFlash(address) {
      if (address === PARTITION_TABLE_OFFSET) return CORES3_TABLE
      if (address === 0x10000) return makeAppHeader()
      throw new Error(`unexpected read: 0x${address.toString(16)}`)
    },
    async writeFlash() {
      calls.push('write')
    },
  }
  const result = await installModToDevice(async () => fakeLoader, {}, makeArchive(), {
    onPreflight: () => false,
  })
  assert.equal(result.status, DEVICE_OPERATION_STATUS.CANCELLED)
  assert.equal(result.operation, 'install')
  assert.deepEqual(calls, ['disconnect'])
})

test('Installing a current Host API archive with Media Player requirements rejects older hosts before writing', async () => {
  const base = new URL('../mod-gallery/samples/media-player/', import.meta.url)
  const definition = JSON.parse(readFileSync(new URL('stackchan-mod.json', base), 'utf8'))
  const archive = new Uint8Array(readFileSync(new URL('../simulator/samples/stackchan-sample-mod.xsa', import.meta.url)))
  const current = firmwareDescriptorVersion('10.1.1')
  for (const version of ['10.0.1', '10.0.1+stackchan.1', '10.0.1+stackchan.4', current]) {
    let writes = 0,
      confirmations = 0,
      disconnects = 0
    const loader = {
      transport: {
        async disconnect() {
          disconnects++
        },
      },
      async main() {
        return 'ESP32-S3'
      },
      async readFlash(address) {
        if (address === PARTITION_TABLE_OFFSET) return CORES3_TABLE
        if (address === 0x10000) return makeAppHeader(version)
        throw new Error(`unexpected read: ${address}`)
      },
      async writeFlash() {
        writes++
      },
    }
    const install = installModToDevice(async () => loader, {}, archive, {
      verify: false,
      onPreflight({ chip, firmware }) {
        const result = inspectDeploymentCompatibility(definition.targets[0], {
          chip,
          firmwareVersion: firmware.version,
          hostApiVersion: firmware.hostApiVersion,
          xsVersion: xsArchiveVersion(archive),
          entrypoints: definition.entrypoints ?? ['mod'],
          requirements: definition.capabilities,
          requireArchive: true,
          requireFirmware: true,
        })
        if (!result.compatible) throw new Error(result.diagnostics.map((item) => item.code).join(','))
        confirmations++
        return true
      },
    })
    if (version === current) {
      assert.equal((await install).status, DEVICE_OPERATION_STATUS.INSTALLED)
      assert.equal(writes, 1)
      assert.equal(confirmations, 1)
    } else {
      const hostApi = version.includes('+stackchan.') ? version.split('+stackchan.')[1] : '0'
      await assert.rejects(install, new RegExp(`API ${hostApi} `))
      assert.equal(writes, 0)
      assert.equal(confirmations, 0)
    }
    assert.equal(disconnects, 1)
  }
})

test('installModToDevice reads the table, targets the xs offset, and resets', async () => {
  const archive = makeArchive()
  const calls = []
  const fakeLoader = {
    async main() {
      calls.push(['main'])
      return 'ESP32-S3'
    },
    async readFlash(addr, size) {
      calls.push(['readFlash', addr, size])
      if (addr === PARTITION_TABLE_OFFSET) return CORES3_TABLE
      if (addr === 0x10000) return makeAppHeader()
      if (addr === 0xfa0000 && size === 32 && calls.some(([name]) => name === 'writeFlash')) return archive
      return new Uint8Array(size).fill(0xff)
    },
    async writeFlash(opts) {
      calls.push(['writeFlash', opts.fileArray[0].address, opts.fileArray[0].data.length])
      assert.equal(opts.fileArray[0].address, 0xfa0000)
      assert.equal(opts.flashSize, 'keep')
      assert.equal(opts.eraseAll, false)
      assert.equal(opts.fileArray[0].data.length, archive.length)
      opts.reportProgress?.(0, archive.length, archive.length)
    },
    async resetToRunApp() {
      calls.push(['resetToRunApp'])
    },
  }
  let progress = 0
  let preflight
  const result = await installModToDevice(async () => fakeLoader, {}, archive, {
    onProgress: (ratio) => (progress = ratio),
    onPreflight: (information) => {
      preflight = information
      return true
    },
  })
  assert.deepEqual(
    calls.map((c) => c[0]),
    ['main', 'readFlash', 'readFlash', 'writeFlash', 'readFlash', 'resetToRunApp'],
  )
  assert.equal(progress, 1)
  assert.equal(result.verified, true)
  assert.equal('backup' in result, false)
  assert.deepEqual(preflight.firmware, {
    version: '8.3.1+stackchan.1',
    moddableVersion: '8.3.1',
    hostApiVersion: 1,
    projectName: 'xs_esp32',
  })
})

test('installModToDevice does not reboot when readback verification fails', async () => {
  const archive = makeArchive()
  const calls = []
  let wrote = false
  const fakeLoader = {
    transport: {
      async disconnect() {
        calls.push('disconnect')
      },
    },
    async main() {
      return 'ESP32-S3'
    },
    async readFlash(address, size) {
      if (address === PARTITION_TABLE_OFFSET) return CORES3_TABLE
      if (address === 0x10000) return makeAppHeader()
      if (address === 0xfa0000 && wrote) {
        const mismatched = archive.slice()
        mismatched[mismatched.length - 1] ^= 0xff
        return mismatched
      }
      throw new Error(`unexpected read: 0x${address.toString(16)} / ${size}`)
    },
    async writeFlash() {
      wrote = true
      calls.push('write')
    },
    async resetToRunApp() {
      calls.push('reset')
    },
  }

  await assert.rejects(
    installModToDevice(async () => fakeLoader, {}, archive),
    /書き込み後の検証に失敗しました/,
  )
  assert.deepEqual(calls, ['write', 'disconnect'])
})

test('installModToDevice rejects a MOD larger than the partition', async () => {
  const big = makeArchive(0x50000)
  const fakeLoader = {
    async main() {
      return 'ESP32-S3'
    },
    async readFlash() {
      return CORES3_TABLE
    },
    async writeFlash() {
      throw new Error('should not write')
    },
    async resetToRunApp() {},
  }
  await assert.rejects(
    installModToDevice(async () => fakeLoader, {}, big),
    /MODが大きすぎます/,
  )
})

test('archive helpers validate the header size and compare verification bytes', () => {
  const archive = makeArchive(64)
  assert.equal(xsArchiveByteLength(archive), 64)
  assert.equal(xsArchiveByteLength(new Uint8Array(8)), null)
  assert.equal(equalBytes(archive, archive.slice()), true)
  archive[10] = 1
  assert.equal(equalBytes(archive, makeArchive(64)), false)
})

test('removeModFromDevice clears the first xs sector and reboots', async () => {
  const calls = []
  let wrote = false
  const fakeLoader = {
    async main() {
      return 'ESP32-S3'
    },
    async readFlash(address, size) {
      if (address === PARTITION_TABLE_OFFSET) return CORES3_TABLE
      if (address === 0x10000) return makeAppHeader()
      if (address === 0xfa0000 && wrote) return new Uint8Array(size).fill(0xff)
      throw new Error(`unexpected read: 0x${address.toString(16)} / ${size}`)
    },
    async writeFlash(options) {
      calls.push(options.fileArray[0])
      wrote = true
    },
    async resetToRunApp() {
      calls.push('reset')
    },
  }
  let preflight
  const result = await removeModFromDevice(
    async () => fakeLoader,
    {},
    {
      onPreflight: (information) => {
        preflight = information
        return true
      },
    },
  )
  assert.equal(calls[0].address, 0xfa0000)
  assert.equal(calls[0].data.length, 4096)
  assert.equal(calls[1], 'reset')
  assert.equal(preflight.firmware.version, '8.3.1+stackchan.1')
  assert.equal(result.verified, true)
  assert.equal('backup' in result, false)
})

test('removeModFromDevice returns cancellation without writing', async () => {
  const calls = []
  const fakeLoader = {
    transport: {
      async disconnect() {
        calls.push('disconnect')
      },
    },
    async main() {
      return 'ESP32-S3'
    },
    async readFlash(address) {
      if (address === PARTITION_TABLE_OFFSET) return CORES3_TABLE
      if (address === 0x10000) return makeAppHeader()
      throw new Error(`unexpected read: 0x${address.toString(16)}`)
    },
    async writeFlash() {
      calls.push('write')
    },
  }

  const result = await removeModFromDevice(async () => fakeLoader, {}, { onPreflight: () => false })
  assert.equal(result.status, DEVICE_OPERATION_STATUS.CANCELLED)
  assert.equal(result.operation, 'remove')
  assert.deepEqual(calls, ['disconnect'])
})

test('removeModFromDevice rejects an xs partition smaller than the blank archive', async () => {
  const tinyXsTable = makePartitionTable([
    { type: 0x00, subtype: 0x00, offset: 0x10000, size: 0x100000, label: 'factory' },
    { type: 0x40, subtype: 0x01, offset: 0x110000, size: 2048, label: 'xs' },
  ])
  const calls = []
  const fakeLoader = {
    async main() {
      return 'ESP32-S3'
    },
    async readFlash(address) {
      if (address === PARTITION_TABLE_OFFSET) return tinyXsTable
      throw new Error(`unexpected read: 0x${address.toString(16)}`)
    },
    async writeFlash() {
      calls.push('write')
    },
  }

  await assert.rejects(
    removeModFromDevice(async () => fakeLoader, {}),
    /xsパーティションが小さすぎます/,
  )
  assert.deepEqual(calls, [])
})

test('removeModFromDevice reports reset failure without losing verified success', async () => {
  const logs = []
  const prompts = []
  let wrote = false
  const fakeLoader = {
    async main() {
      return 'ESP32-S3'
    },
    async readFlash(address, size) {
      if (address === PARTITION_TABLE_OFFSET) return CORES3_TABLE
      if (address === 0x10000) return makeAppHeader()
      if (address === 0xfa0000 && wrote) return new Uint8Array(size).fill(0xff)
      throw new Error(`unexpected read: 0x${address.toString(16)} / ${size}`)
    },
    async writeFlash() {
      wrote = true
    },
    async resetToRunApp() {
      throw new Error('USB reset unavailable')
    },
  }

  const result = await removeModFromDevice(
    async () => fakeLoader,
    {},
    {
      onLog: (message) => logs.push(message),
      onPrompt: (message) => prompts.push(message),
    },
  )
  assert.equal(result.status, DEVICE_OPERATION_STATUS.REMOVED)
  assert.equal(result.verified, true)
  assert.match(logs.at(-1), /自動リセットに失敗/)
  assert.match(prompts.at(-1), /RESETボタン/)
})
