import { createCascadedConversation } from 'stackchan/voice/cascaded'
import TCP from 'embedded:io/socket/tcp'
import Timer from 'timer'
import { createPcmSink, createPcmSource, mono, pcmMedia } from 'stackchan/voice/adapters'
import { openModConversation } from 'mod-conversation'
import { createVoiceScope } from 'stackchan/voice/scope'
import sceneMod from 'study-scene'
import pttMod from 'study-ptt'
import conversationMod from 'study-conversation'
import miniMod from 'study-counter'
import httpMod from 'study-http'
import bleMod from 'study-ble'
import { defineMod } from 'mod-kit'
import { createMediaSetup } from 'study-media'
import cameraMod from 'study-camera'

const pause = ms => new Promise(resolve => Timer.set(resolve, ms))
const ok = value => ({ ok: true, value })
const assert = (value, label) => {
  if (!value) throw new Error(label)
}
function gate() {
  let release
  const promise = new Promise(resolve => { release = resolve })
  return { promise, release }
}
async function until(predicate, label) {
  for (let counter = 0; counter < 100; counter++) {
    if (predicate()) return
    await pause(10)
  }
  throw new Error(label)
}
function fixture(parts = {}) {
  const actions = new Map()
  const balloons = []
  const context = {
    ...parts,
    ui: {
      drawer: {
        addDrawerButton(action) {
          actions.set(action.key, action.callback)
          return { [Symbol.dispose]() { actions.delete(action.key) } }
        },
        removeDrawerButton(key) { actions.delete(key) },
      },
      showBalloon(message) {
        balloons.push(message)
        return { [Symbol.dispose]() {} }
      },
      hideBalloon() {},
    },
  }
  return { context, actions, balloons, run: key => actions.get(key)() }
}

async function sceneTest(host) {
  let event
  let playCount = 0
  const f = fixture({
    input: { touchPanel: { subscribe(fn) { event = fn; return () => { event = undefined } } } },
    scene: {
      create(timeline) {
        const created = host.scene.create(timeline)
        assert(created.ok, 'real Scene creation')
        const real = created.value
        return ok({
          play() { playCount++; return real.play() },
          stop() { return real.stop() },
        })
      },
    },
  })
  await sceneMod.onContextCreated(f.context, {})
  event({ tap: true })
  await pause(250)
  assert(playCount === 1, 'second Scene did not start before release')
  await pause(1250)
  assert(playCount === 2, 'next Scene restarted without timer polling')
  event({ tap: true })
  await sceneMod.onClose()
  assert(!event && playCount === 2, 'Scene stopped and unplugged')
}
function createButton() {
  const listeners = new Set()
  return {
    subscribe(handler) {
      listeners.add(handler)
      return () => listeners.delete(handler)
    },
    get listenerCount() {
      return listeners.size
    },
    emit(event) {
      for (const handler of [...listeners]) handler(event)
    },
  }
}

async function pttTest() {
  const record = gate()
  const play = gate()
  let recordCount = 0
  let playCount = 0
  const button = createButton()
  let originalCalls = 0
  button.subscribe(() => originalCalls++)
  const f = fixture({ input: { button: { a: button } }, audio: {
    microphone: {},
    record() { recordCount++; return record.promise },
    playAudio() { playCount++; return play.promise },
  } })
  await pttMod.onContextCreated(f.context,{})
  button.emit({ pressed: true })
  let closed = false
  const close = pttMod.onClose().then(() => { closed = true })
  await pause(10)
  button.emit({ pressed: true })
  assert(recordCount === 1 && !closed && originalCalls === 2 && button.listenerCount === 1, '02 must release button and wait for recording')
  record.release(ok(new ArrayBuffer(16)))
  await close
  assert(playCount === 0, '02 started playback after close')

  const donePlay = gate()
  const f2 = fixture({ input: { button: { a: button } }, audio: {
    microphone: {},
    async record() { return ok(new ArrayBuffer(16)) },
    playAudio() { playCount++; return donePlay.promise },
  } })
  await pttMod.onContextCreated(f2.context,{})
  button.emit({ pressed: true })
  await until(() => playCount === 1, '02 did not start playback')
  let stopped = false
  const close2 = pttMod.onClose().then(() => { stopped = true })
  await pause(10)
  assert(!stopped, '02 teardown got ahead of playback')
  donePlay.release(ok(undefined))
  await close2
}
async function conversationTest(host) {
  let contacts = 0
  const live = host.conversation.LiveConversation.create({
    provider: { signaling: {
      async createSession() { contacts++; throw new Error('unexpected signaling during create') },
      async hangup() { contacts++ },
    } },
  })
  const options = { get stt() { contacts++; throw new Error('unexpected provider access during create') } }
  const cascaded = host.conversation.CascadedConversation.create({ provider: options })
  assert(live.ok && cascaded.ok &&
    typeof live.value.start === 'function' && typeof cascaded.value.start === 'function' &&
    typeof live.value.submit === 'undefined' && typeof cascaded.value.submit === 'undefined' &&
    contacts === 0, '03 create must only prepare a start handle')
  const capture = createPcmSource(mono(16000), 2560)
  let played = 0
  let closes = 0
  let generation = 0
  const sink = createPcmSink(mono(24000), bytes => { played += bytes.byteLength })
  const lease = {
    input: capture.output, media: pcmMedia,
    output: {
      ...sink, budget: { maxBufferedMs: 250, maxBufferedBytes: 24000 },
      begin(_id, epoch) { assert(epoch === generation, '03 wrong epoch'); return sink },
      async finish(outputId) { return { outputId, generation, state: 'played', position: {basis:'estimate', renderedFrames: played/2, sampleRate:24000} } },
      async fence(next) { generation = next; return [] },
    },
    async setInputEnabled() {},
    setVolume() {},
    async close() { closes++; capture.end() },
  }
  const audioRuntime = { async acquire() { return lease } }
  const button = createButton()
  const microphone = { id:'test-mic', runtime:audioRuntime }
  const speaker = { id:'test-spk', runtime:audioRuntime }
  const owners = new Set()
  const f = fixture({ input:{ button:{ a:button } }, audio:{ pcm:{ createSink:createPcmSink, createSource:createPcmSource } },
    conversation: {
      PushToTalk: host.conversation.PushToTalk,
      CascadedConversation: {
        create({ provider, ...options }) {
          return { ok: true, value: {
            start: () => openModConversation({ ...options, microphone, speaker,
              conversation: createCascadedConversation(provider) }, owners, () => false),
          } }
        },
      },
    },
  })
  await conversationMod.onContextCreated(f.context,{})
  button.emit({kind:'button', pressed:true})
  await pause(40)
  await capture.push(new Uint8Array(640))
  button.emit({kind:'button', pressed:false})
  await until(() => f.balloons.some(message => message.includes('Local turn completed')), '03 did not finish local turn')
  assert(f.balloons.some(message => message.includes('(640 bytes)')) && played > 0, '03 did not consume mic and emit TTS fixture')
  await conversationMod.onClose()
  assert(closes === 1 && button.listenerCount === 0 && owners.size === 0, '03 did not release audio/button')
  let releaseCount = 0
  let signalFailure
  const fatalOwners = new Set()
  const engine = {
    capabilities: { inputRoles: [], textInput: false, imageInput: false },
    async open({ onEvent }) {
      signalFailure = () => onEvent({ type:'error', fatal:true, code:'provider_error', message:'test provider stopped' })
      return { async setInputEnabled() {}, async close() {
        releaseCount++
        return { reason:'aborted', remoteFinalization:'not-required' }
      } }
    },
  }
  const runtime = {
    async acquire(_mic, _speaker, _media, { onLevel }) {
      assert(onLevel === undefined, '03 started unused volume polling')
      return { ...lease, close: async () => {} }
    },
  }
  const open = () => openModConversation({
    microphone: { id:'m', runtime }, speaker: { id:'s', runtime }, conversation: engine,
  }, fatalOwners, () => false)
  for (let repeat = 0; repeat < 8; repeat++) {
    const session = await open()
    assert(session.ok && fatalOwners.size === 1, '03 did not track provider startup')
    signalFailure()
    await until(() => fatalOwners.size === 0, '03 fatal provider retained its owner')
    assert((await session.value.close()).ok, '03 explicit close after fatal cleanup was not idempotent')
  }
  assert(releaseCount === 8, '03 terminal cleanup repeated or skipped')
  const busy = {
    async acquire() { throw Object.assign(new Error('fixture busy'), { code: 'device_busy' }) },
  }
  const rejected = await openModConversation({
    microphone: { id:'m', runtime:busy }, speaker: { id:'s', runtime:busy }, conversation: engine,
  }, fatalOwners, () => false)
  assert(!rejected.ok && rejected.error.code === 'audio-busy' && fatalOwners.size === 0, '03 busy ownership or error code')

}
function touch(content) {
  const behavior = content?.behavior
  assert(behavior?.onTouchEnded, 'no touch target')
  behavior.onTouchBegan?.(content, 0, 1, 1)
  behavior.onTouchEnded(content, 0, 1, 1)
}
async function miniTest(host) {
  await miniMod.onContextCreated(host,{})
  try {
    // Instrument the real installed simulator UI; this is not part of the MOD API.
    const v = host.ui.controller.application.first.behavior
    const apps = v.appBar.content('appsButton')
    const back = v.appBar.content('backButton')
    function choose() {
      assert(apps.visible && apps.active, 'counter not listed by launcher')
      touch(apps)
    }
    async function launch() {
      choose()
      await pause(48)
      const button = v.main.first.first.first.first
      touch(button)
      await pause(360)
      const counter = v.main.first.first.next
      assert(counter?.style && counter.string.includes('Counter: 0'), 'counter did not render zero')
      touch(counter)
      assert(counter.string.includes('Counter: 1'), 'counter contact did not increment')
      return counter
    }
    const first = await launch()
    touch(back)
    await pause(54)
    assert(v.main === v.faceMain, 'counter close did not return to the face')
    touch(first)
    assert(first.string.includes('Counter: 1'), 'counter continued accepting input after its scope closed')
    await launch()
    touch(back)
    await pause(54)
  } finally {
    await miniMod.onClose()
  }
}
function getStatus(port = 8080) {
  return new Promise((resolve, reject) => {
    let socket, response = '', sent = false
    const timeout = Timer.set(() => done(new Error('05 loopback deadline')), 1200)
    const request = ArrayBuffer.fromString('GET /status HTTP/1.1\r\nHost: localhost\r\nConnection: close\r\n\r\n')
    let ended = false
    const done = error => {
      if (ended) return
      ended = true
      Timer.clear(timeout)
      socket?.close()
      if (error) reject(error)
      else resolve()
    }
    try {
      socket = new TCP({
        address: '127.0.0.1', port,
        onWritable(count) { if (!sent && count >= request.byteLength) { sent=true; this.write(request) } },
        onReadable(count) {
          response += String.fromArrayBuffer(this.read(count))
          const split = response.indexOf('\r\n\r\n')
          if (split >= 0) {
            const body = response.slice(split+4)
            const expected = '{"device":"Stack-chan","status":"ready","readOnly":true}'
            if (body.length >= expected.length) {
              done(response.startsWith('HTTP/1.1 200') && body === expected ? undefined : new Error('05 unexpected response'))
            }
          }
        },
        onError() { done(new Error('05 loopback closed before body')) },
      })
    } catch(error) { done(error) }
  })
}
async function httpTest(host) {
  const { connectivity } = host
  const f = fixture({ connectivity })
  await httpMod.onContextCreated(f.context,{})
  f.run('api-study-05-http-start')
  await getStatus()
  const routes = [{ method: 'GET', path: '/status', handle: c =>
    c.json({ device: 'Stack-chan', status: 'ready', readOnly: true }) }]
  const pending = connectivity.HttpServer.create({ port: 8080, routes })
  assert(pending.ok, '05 create should not try to bind an occupied port')
  const late = pending.value.start()
  assert(!late.ok && late.error.code === 'http-listen-failed', '05 port conflict should return Err from start')
  const invalid = connectivity.HttpServer.create({ port: 8081, routes: [...routes, ...routes] })
  assert(!invalid.ok && invalid.error.code === 'http-invalid-options', '05 should reject duplicate routes at create')
  const prepared = connectivity.HttpServer.create({ port: 8081, routes })
  assert(prepared.ok, '05 valid configuration should be accepted')
  const samePort = connectivity.HttpServer.create({ port: 8081, routes })
  assert(samePort.ok, '05 second configuration should be accepted')
  const active = samePort.value.start()
  assert(active.ok, '05 create must not borrow the port')
  const other = prepared.value.start()
  assert(!other.ok && other.error.code === 'http-listen-failed', '05 start must detect an occupied port')
  f.run('api-study-05-http-stop')
  await getStatus(8081)
  assert(active.value.close().ok, '05 independent listener closes')
  const reopened = pending.value.start()
  assert(reopened.ok && reopened.value.close().ok && reopened.value.close().ok, '05 retries start after release; close is idempotent')
  f.run('api-study-05-http-start')
  await getStatus()
  await httpMod.onClose()
  assert(f.actions.size === 0, '05 drawer leaked')
  const f2 = fixture({ connectivity })
  await httpMod.onContextCreated(f2.context,{})
  f2.run('api-study-05-http-start')
  await getStatus()
  await httpMod.onClose()
}
async function bleTest() {
  let receiving, removed=0, closed=0, writes=0
  const session = {
    subscribe(name, handler) {
      assert(name === 'fixed-lab-message', '06 subscription does not match')
      receiving=handler
      return () => { removed++; receiving=undefined }
    },
    async send(peer, type, payload) {
      assert(peer==='peer-a' && type==='fixed-lab-message' && payload.text==='PONG', '06 malformed PONG')
      writes++
    },
    close() { closed++ },
  }
  const f=fixture({connectivity:{localPeer:{ async open(options) { assert(options.transport==='ble','06 not BLE'); return {ok:true,value:session} } }}})
  await bleMod.onContextCreated(f.context,{})
  await f.run('api-study-06-ble-start')
  receiving({peer:{id:'peer-a'},payload:{text:'NOOP'}})
  receiving({peer:{id:'peer-a'},payload:{text:'PING'}})
  await until(()=> writes===1, '06 did not reply')
  await bleMod.onClose()
  assert(!receiving && removed===1 && closed===1 && f.actions.size===0, '06 BLE cleanup')
}
async function mediaTest() {
  const playback=gate()
  let paused=0,resumed=0,stopped=0
  const handle={
    state:'playing', done:playback.promise,
    async pause() { paused++; this.state='paused' },
    async resume() { resumed++; this.state='playing' },
    async close() { stopped++; playback.release(); return {ok:true,value:undefined} },
  }
  const f=fixture({audio:{createCancelScope:createVoiceScope, media:{
    async open({url,mode}) { assert(url==='http://127.0.0.1/fixture' && mode==='finite','07 wrong open'); return {ok:true,value:handle} },
    async stop() { throw new Error('07 may never stop other owner') },
  }}})
  const mod=defineMod({ setup: createMediaSetup('http://127.0.0.1/fixture') })
  await mod.onContextCreated(f.context,{})
  await f.run('api-study-07-media-start')
  await f.run('api-study-07-media-pause')
  await f.run('api-study-07-media-resume')
  await mod.onClose()
  assert(paused===1 && resumed===1 && stopped===1 && f.actions.size===0, '07 did not scope media')
}
async function cameraTest() {
  const frame=gate()
  let started=0,stopped=0,released=0
  const f=fixture({camera:{
    async open(options) {
      assert(options.imageType==='rgb565le','08 format mismatch')
      started++
      return {ok:true,value:{
        async capture() { return {ok:true,value:await frame.promise} },
        async close() { await frame.promise; stopped++; return {ok:true,value:undefined} },
        async [Symbol.asyncDispose]() { await this.close() },
      }}
    },
  }})
  await cameraMod.onContextCreated(f.context,{})
  const photo=f.run('api-study-08-capture')
  await pause(10)
  let closed=false
  const close=cameraMod.onClose().then(() => { closed=true })
  await pause(10)
  assert(started===1 && !closed,'08 close got ahead of frame')
  frame.release({width:160,height:120,imageType:'rgb565le',buffer:new ArrayBuffer(38400),close(){released++}})
  await photo
  await close
  assert(released===1 && stopped===1 && f.actions.size===0 && f.balloons.length===0, '08 camera cleanup')
}
export const onLaunch = () => true
export async function onContextCreated(context) {
  for (const [label, test] of [
    ['01-scene', sceneTest], ['02-ptt', pttTest], ['03-conversation', conversationTest],
    ['04-miniapp', miniTest], ['05-http', httpTest], ['06-ble', bleTest],
    ['07-media', mediaTest], ['08-camera', cameraTest],
  ]) {
    try {
      await test(context)
      trace(`[api-loop] PASS ${label}\n`)
    } catch (error) {
      trace(`[api-loop] FAIL ${label}: ${String(error)}\n`)
      throw error
    }
  }
  trace('[api-loop] all eight behavioral fixtures passed\n')
}
