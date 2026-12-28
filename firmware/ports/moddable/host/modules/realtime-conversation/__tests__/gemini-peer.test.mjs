// Copyright (c) 2026 Shinya Ishikawa
// SPDX-License-Identifier: Apache-2.0

import assert from 'node:assert/strict'
import { spawnSync } from 'node:child_process'
import { mkdtempSync, rmSync } from 'node:fs'
import { tmpdir } from 'node:os'
import path from 'node:path'
import test from 'node:test'
import { fileURLToPath } from 'node:url'

test('Gemini selects its events stream, discards stale frames and recognizes DTX only after turn end', {
  skip: process.platform === 'win32' ? 'requires a POSIX C11 compiler' : false,
}, () => {
  const directory = mkdtempSync(path.join(tmpdir(), 'stackchan-gemini-'))
  try {
    const program = path.join(directory, 'peer')
    const fixture = fileURLToPath(new URL('gemini-peer.c', import.meta.url))
    const compile = spawnSync(
      process.env.CC ?? 'cc',
      ['-std=c11', '-Wall', '-Wextra', '-Werror', fixture, '-o', program],
      {
        encoding: 'utf8',
      },
    )
    assert.ifError(compile.error)
    assert.equal(compile.status, 0, compile.stdout + compile.stderr)
    const run = spawnSync(program, [], { timeout: 5000, encoding: 'utf8' })
    assert.ifError(run.error)
    assert.equal(run.status, 0, run.stdout + run.stderr)
  } finally {
    rmSync(directory, { force: true, recursive: true })
  }
})
