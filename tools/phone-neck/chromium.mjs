import { spawn } from 'node:child_process'
import { access, mkdtemp, readFile, rm } from 'node:fs/promises'
import { tmpdir } from 'node:os'
import { join } from 'node:path'
import { setTimeout as sleep } from 'node:timers/promises'

export async function until(label, read, timeoutMs = 15000) {
  const deadline = Date.now() + timeoutMs
  while (Date.now() < deadline) {
    const value = await read()
    if (value) return value
    await sleep(80)
  }
  throw new Error('Timed out waiting for ' + label)
}

async function executable() {
  const candidates = [
    process.env.CHROME_PATH,
    process.env.PROGRAMFILES && join(process.env.PROGRAMFILES, 'Google/Chrome/Application/chrome.exe'),
    process.env['PROGRAMFILES(X86)'] && join(process.env['PROGRAMFILES(X86)'], 'Microsoft/Edge/Application/msedge.exe'),
    '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome',
    '/usr/bin/google-chrome', '/usr/bin/chromium', '/usr/bin/chromium-browser',
  ]
  for (const candidate of candidates.filter(Boolean)) {
    try { await access(candidate); return candidate } catch {}
  }
  throw new Error('Set CHROME_PATH to a Chromium browser executable')
}

export async function launchChrome(flags = []) {
  const binary = await executable()
  const profile = await mkdtemp(join(tmpdir(), 'phone-neck-chromium-'))
  const env = { ...process.env }
  delete env.PHONE_NECK_CALLER_URL
  const proc = spawn(binary, [
    '--headless=new', '--disable-gpu', '--no-first-run', '--remote-debugging-port=0',
    '--user-data-dir=' + profile, ...flags, 'about:blank',
  ], {windowsHide:true, stdio:'ignore', env})
  const exited = new Promise(resolve => { proc.once('exit', resolve); proc.once('error', resolve) })
  const sockets = []
  async function close() {
    for (const ws of sockets) ws.close()
    proc.kill()
    await exited
    await rm(profile, {recursive:true, force:true, maxRetries:10, retryDelay:100})
  }
  let port
  try {
    port = await until('browser debugging port', async () => {
      try { return (await readFile(join(profile, 'DevToolsActivePort'), 'utf8')).split('\n')[0] }
      catch { return null }
    })
  } catch (error) { await close(); throw error }

  async function tab(url, onEvent) {
    const target = await (await fetch('http://127.0.0.1:' + port + '/json/new?about:blank', {method:'PUT'})).json()
    const ws = new WebSocket(target.webSocketDebuggerUrl)
    sockets.push(ws)
    await new Promise((resolve, reject) => { ws.onopen = resolve; ws.onerror = reject })
    let id = 0
    const pending = new Map()
    ws.onmessage = event => {
      const message = JSON.parse(event.data)
      if (message.id) pending.get(message.id)?.(message)
      else onEvent?.(message)
    }
    async function send(method, params = {}) {
      const current = ++id
      let timer
      try {
        const response = await new Promise((resolve, reject) => {
          pending.set(current, resolve)
          timer = setTimeout(() => reject(new Error('CDP timeout ' + method)), 10000)
          ws.send(JSON.stringify({id:current, method, params}))
        })
        if (response.error || response.result.exceptionDetails) throw new Error('CDP ' + method + ' failed')
        return response.result
      } finally {
        clearTimeout(timer)
        pending.delete(current)
      }
    }
    const evaluate = async expression => (await send('Runtime.evaluate', {
      expression, awaitPromise:true, returnByValue:true, userGesture:true,
    })).result.value
    evaluate.send = send
    await send('Runtime.enable')
    await send('Page.navigate', {url})
    return evaluate
  }
  return { tab, close }
}
