import assert from 'node:assert/strict'
import { chromium } from 'playwright-core'
import { resolveChromium } from '../test-preview-server.mjs'

const urls = process.argv.slice(2)
if (urls.length !== 2) throw new Error('Pass the baseline and updated Vite home page URLs')

const runs = Number(process.env.STACKCHAN_SCENE_BENCHMARK_RUNS ?? 5)
if (!Number.isSafeInteger(runs) || runs < 1)
  throw new Error('STACKCHAN_SCENE_BENCHMARK_RUNS must be a positive integer')
const browser = await chromium.launch({ executablePath: resolveChromium(), headless: true })
const results = urls.map((url) => ({ url, samples: [], failures: [] }))
try {
  for (let run = 0; run < runs; run += 1) {
    for (const result of results) {
      const context = await browser.newContext({ locale: 'ja-JP', viewport: { width: 1366, height: 900 } })
      try {
        const page = await context.newPage()
        page.setDefaultTimeout(15_000)
        const sample = await measure(page, result.url)
        result.samples.push(sample)
        console.log(`${result.url} run ${run + 1}: ${JSON.stringify(sample)}`)
      } catch (error) {
        const message = error instanceof Error ? (error.stack ?? error.message) : String(error)
        console.error(`${result.url} run ${run + 1}: ${message}`)
        result.failures.push({ run: run + 1, message })
      } finally {
        await context.close()
      }
    }
  }
} finally {
  await browser.close()
}

function summarize(values) {
  if (!values.length) return null
  const sorted = values.toSorted((left, right) => left - right)
  const middle = Math.floor(sorted.length / 2)
  const median = sorted.length % 2 ? sorted[middle] : (sorted[middle - 1] + sorted[middle]) / 2
  return { median, range: [sorted[0], sorted.at(-1)] }
}

for (const { url, samples, failures } of results) {
  console.log(
    JSON.stringify({
      url,
      clickToHostFrameMs: summarize(samples.map(({ clickToHostFrameMs }) => clickToHostFrameMs)),
      playbackFrameP95Ms: summarize(samples.map(({ playbackFrameP95Ms }) => playbackFrameP95Ms)),
      playbackFramesOver50Ms: summarize(samples.map(({ playbackFramesOver50Ms }) => playbackFramesOver50Ms)),
      successCount: samples.length,
      failureCount: failures.length,
      failures,
    })
  )
}
if (results.some(({ failures }) => failures.length)) process.exitCode = 1

async function measure(page, url) {
  const response = await page.goto(url)
  assert.ok(response?.ok(), 'tool list loads')
  await page
    .getByRole('main')
    .getByRole('link', { name: /Scene Studio/ })
    .click()
  const preview = page.locator('[data-scene-preview]')
  await page.getByRole('spinbutton', { name: '長さ（ms）', exact: true }).fill('6500')
  await page.getByRole('button', { name: '長さを適用', exact: true }).click()
  assert.equal(await page.getByRole('slider', { name: '編集カーソル', exact: true }).getAttribute('max'), '6500')
  const build = page.getByRole('button', { name: 'ビルドして再生', exact: true })
  await build.evaluate((button) => {
    const hasBook = (host) => {
      const screen = host?.querySelector('canvas[aria-hidden="true"]')
      if (!screen) return false
      const pixels = screen.getContext('2d').getImageData(140, 183, 40, 20).data
      let book = 0
      for (let i = 0; i < pixels.length; i += 4) {
        const r = pixels[i]
        const g = pixels[i + 1]
        const b = pixels[i + 2]
        if (r > 145 && r - g > 42 && g - b > 25 && pixels[i + 3] > 200) book += 1
      }
      return book > 700
    }
    window.sceneBenchmarkIdle = () => hasBook(document.querySelector('[data-preview-status="idle"]'))
    button.addEventListener(
      'click',
      () => {
        const started = performance.now()
        const observe = () => {
          const host = document.querySelector('[data-preview-status="playing"][data-preview-archive]')
          if (hasBook(host)) {
            const firstFrame = performance.now()
            const archive = host.dataset.previewArchive
            const playhead = () => document.querySelector('.scene-studio-playback-head')?.style.left
            const initialPlayhead = playhead()
            let previous = firstFrame
            const intervals = []
            const samplePlayback = () => {
              const now = performance.now()
              intervals.push(now - previous)
              previous = now
              if (now - firstFrame < 1000) {
                requestAnimationFrame(samplePlayback)
              } else {
                window.sceneBenchmark = {
                  clickToHostFrameMs: Math.round(firstFrame - started),
                  archive,
                  intervals,
                  initialPlayhead,
                  finalPlayhead: playhead(),
                }
              }
            }
            requestAnimationFrame(samplePlayback)
            return
          }
          if (performance.now() - started < 35_000) requestAnimationFrame(observe)
        }
        requestAnimationFrame(observe)
      },
      { once: true }
    )
  })
  await page.waitForFunction(() => window.sceneBenchmarkIdle())
  const traces = []
  page.on('console', (message) => traces.push(message.text()))
  const [compiler] = await Promise.all([
    page.waitForResponse((entry) => entry.ok() && /\/tools(?:-[^/]+)?\.wasm$/.test(new URL(entry.url()).pathname)),
    build.click(),
  ])
  const wasm = await compiler.body()
  assert.deepEqual([...wasm.subarray(0, 4)], [0, 97, 115, 109], 'tools.wasm compiled the edited scene')
  const sample = await page.waitForFunction(() => window.sceneBenchmark, undefined, { timeout: 35_000 })
  const { clickToHostFrameMs, archive, intervals, initialPlayhead, finalPlayhead } = await sample.jsonValue()
  assert.ok(parseFloat(finalPlayhead) > parseFloat(initialPlayhead), 'the playback cursor advanced during sampling')
  const token = /^scene-studio-(.+)\.xsa$/.exec(archive)?.[1]
  assert.ok(token, 'the current XSA was loaded')
  await preview.and(page.locator('[data-preview-status="finished"]')).waitFor()
  assert.ok(traces.some((message) => message.includes(`[scene-studio:${token}] started`)))
  assert.ok(traces.some((message) => message.includes(`[scene-studio:${token}] finished`)))
  return {
    clickToHostFrameMs,
    playbackFrameP95Ms: Math.round(
      intervals.toSorted((left, right) => left - right)[Math.ceil(intervals.length * 0.95) - 1]
    ),
    playbackFramesOver50Ms: intervals.filter((ms) => ms > 50).length,
  }
}
