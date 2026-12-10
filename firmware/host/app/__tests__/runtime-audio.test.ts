import assert from 'node:assert/strict'
import { dirname, resolve } from 'node:path'
import { test } from 'node:test'
import { fileURLToPath } from 'node:url'

import type { BorrowedAudioBuffer } from '../../modules/audio/audio-buffer.js'
import type { FiniteMediaSource, LiveMediaSource, MediaOpenOptions } from '../../modules/audio/media-types.js'
import type { SpeechPlayback } from '../../modules/audio/speech-playback-types.js'
import { writeAliasPackage, writeAliasPackageSubpath } from '../../modules/testing/node-alias-package.js'
import type { Result } from '../../modules/util/result.js'

function unwrap<T>(result: Result<T, unknown>) {
  assert.ok(result.ok, JSON.stringify(result))
  return result.value
}

async function expectAudioError(result: Promise<Result<unknown, { code: string }>> | undefined, code: string) {
  const resolved = await result
  assert.ok(resolved && resolved.ok === false)
  assert.equal(resolved.error.code, code)
}

const mediaOptions = () => ({ signal: new AbortController().signal })
const deviceSession = () => ({
  state: 'idle' as const,
  progress: { position: 0, estimated: false, seekable: false },
  done: Promise.resolve('stopped' as const),
  setVolume() {},
  async stop() {},
  async pause() {},
  async resume() {},
  async seek() {},
})

type RuntimeAudioModule = typeof import('../runtime-audio.js')

function installBareSpecifierPackages(): void {
  const hostRoot = resolve(dirname(fileURLToPath(import.meta.url)), '../..')
  writeAliasPackage(hostRoot, 'domain-values', resolve(hostRoot, 'modules/util/domain-values.js'))
  writeAliasPackage(hostRoot, 'stackchan-result', resolve(hostRoot, 'modules/util/result.js'))
  writeAliasPackageSubpath(hostRoot, 'stackchan', 'voice/scope', resolve(hostRoot, 'modules/voice/scope.js'))
  writeAliasPackage(hostRoot, 'stackchan-util', resolve(hostRoot, 'modules/util/stackchan-util.js'))
  writeAliasPackageSubpath(
    hostRoot,
    'stackchan',
    'voice/audio-arbiter',
    resolve(hostRoot, 'modules/voice/audio-arbiter.js'),
  )
  writeAliasPackage(hostRoot, 'volume-model', resolve(hostRoot, 'modules/preferences/volume-model.js'))
  writeAliasPackage(hostRoot, 'timer', resolve(hostRoot, 'modules/testing/fakes/timer.js'), { hasDefaultExport: true })
  writeAliasPackage(hostRoot, 'mac-address', resolve(hostRoot, 'modules/util/sim/mac-address.js'), {
    hasDefaultExport: true,
  })
}

function fakeSpeechPlayback() {
  return {
    stream: (_text: string, _volume?: number, callback?: (error?: unknown) => void) => callback?.(),
    streamKoe: (_koe: string, _volume?: number, callback?: (error?: unknown) => void) => callback?.(),
  }
}

test('replacing speech playback returns the detached player and allows restoring it', async () => {
  installBareSpecifierPackages()
  const { StackchanRuntimeAudio } = (await import('../runtime-audio.js')) as RuntimeAudioModule
  const spoken: string[] = []
  const original: SpeechPlayback = {
    ...fakeSpeechPlayback(),
    stream: (_text: string, _volume?: number, done?: () => void) => {
      spoken.push('original')
      done?.()
    },
  }
  const replacement: SpeechPlayback = {
    ...fakeSpeechPlayback(),
    stream: (_text: string, _volume?: number, done?: () => void) => {
      spoken.push('replacement')
      done?.()
    },
  }
  const mouths: number[] = []
  const runtime = new StackchanRuntimeAudio(
    { speechPlayback: original },
    { onMouthOpenChanged: (value) => mouths.push(value) },
  )
  const previous = runtime.setSpeechPlayback(replacement)
  assert.equal(previous, original)
  previous.onPlayed?.(2000)
  previous.onDone?.()
  assert.deepEqual(mouths, [])
  await runtime.say('first')
  assert.equal(runtime.setSpeechPlayback(previous), replacement)
  await runtime.say('second')
  assert.deepEqual(spoken, ['replacement', 'original'])
  const release = await runtime.acquireExclusive()
  assert.throws(() => runtime.setSpeechPlayback(replacement), /audio busy/)
  release()
  assert.equal(runtime.setSpeechPlayback(original), original)
})

test('exclusive native audio blocks host playback/recording until its idempotent release', async () => {
  installBareSpecifierPackages()
  const { StackchanRuntimeAudio } = (await import('../runtime-audio.js')) as RuntimeAudioModule
  let stops = 0,
    played = 0
  const runtime = new StackchanRuntimeAudio({
    speechPlayback: fakeSpeechPlayback(),
    speaker: {
      tone: async () => {
        played++
      },
      play: async () => {
        played++
        return true
      },
    },
    webRadio: {
      state: 'playing',
      start: async () => {
        played++
      },
      stop: () => {
        stops++
      },
      setVolume() {},
    },
  })
  const release = await runtime.acquireExclusive()
  assert.equal(stops, 1)
  assert.throws(() => runtime.acquireExclusive(), /audio busy/)
  assert.equal((await runtime.say('hello')).success, false)
  assert.equal((await runtime.sing('a')).success, false)
  await assert.rejects(runtime.record(), /audio busy/)
  await assert.rejects(runtime.tone(440, 20), /audio busy/)
  await assert.rejects(runtime.playAudio(new ArrayBuffer(2) as BorrowedAudioBuffer), /audio busy/)
  await expectAudioError(runtime.webRadio?.open({ url: 'https://example.test/' }), 'audio-busy')
  assert.equal(played, 0)
  release()
  const second = await runtime.acquireExclusive()
  release()
  assert.throws(() => runtime.acquireExclusive(), /audio busy/)
  second()
  await runtime.tone(440, 20)
  assert.equal(played, 1)
})

test('native ownership never interrupts active SpeechPlayback or a pending recording', async () => {
  installBareSpecifierPackages()
  const { StackchanRuntimeAudio } = (await import('../runtime-audio.js')) as RuntimeAudioModule
  let finishSpeech: (() => void) | undefined,
    finishRecord: ((buffer: import('../../modules/audio/audio-buffer.js').OwnedAudioBuffer) => void) | undefined
  const microphone = {
    recording: false,
    start() {},
    stop() {},
    record: () =>
      new Promise<import('../../modules/audio/audio-buffer.js').OwnedAudioBuffer>((resolve) => {
        finishRecord = resolve
      }),
  }
  const runtime = new StackchanRuntimeAudio({
    speechPlayback: {
      stream: (_text, _volume, done) => {
        finishSpeech = () => done?.()
      },
    },
    microphone,
  })
  const speech = runtime.say('hello')
  assert.throws(() => runtime.setSpeechPlayback(fakeSpeechPlayback()), /audio busy/)
  assert.throws(() => runtime.acquireExclusive(), /audio busy/)
  finishSpeech?.()
  await speech
  const recording = runtime.record()
  assert.throws(() => runtime.acquireExclusive(), /audio busy/)
  finishRecord?.(new ArrayBuffer(0) as import('../../modules/audio/audio-buffer.js').OwnedAudioBuffer)
  await recording
  ;(await runtime.acquireExclusive())()
})

test('native ownership is visible during media stop callbacks and rolls back a failed stop', async () => {
  installBareSpecifierPackages()
  const { StackchanRuntimeAudio } = (await import('../runtime-audio.js')) as RuntimeAudioModule
  let fail = true
  const runtime = new StackchanRuntimeAudio({
    speechPlayback: fakeSpeechPlayback(),
    media: {
      async open() {
        throw new Error('unused')
      },
      state: 'playing',
      progress: { position: 0, estimated: false, seekable: false },
      start: async () => {},
      resume: async () => {},
      seek: async () => {},
      pause() {},
      setVolume() {},
      stop() {
        assert.throws(() => runtime.acquireExclusive(), /audio busy/)
        if (fail) throw new Error('stop failed')
      },
    },
  })
  assert.throws(() => runtime.acquireExclusive(), /stop failed/)
  fail = false
  const release = await runtime.acquireExclusive()
  await expectAudioError(
    runtime.media?.open({ url: 'https://example.test/', mode: 'finite' }, mediaOptions()),
    'audio-busy',
  )
  release()
})

test('StackchanRuntimeAudio forwards singing koe to providers that support it', async () => {
  installBareSpecifierPackages()
  const { StackchanRuntimeAudio } = (await import('../runtime-audio.js')) as RuntimeAudioModule
  let received: { koe: string; volume?: number } | undefined
  const runtime = new StackchanRuntimeAudio({
    speechPlayback: {
      stream: (_text, _volume, callback) => callback?.(),
      streamKoe: (koe, volume, callback) => {
        received = { koe, volume }
        callback?.()
      },
    },
  })

  const result = await runtime.sing('#C4,500ki', 0.25)

  assert.deepEqual(received, { koe: '#C4,500ki', volume: 0.25 })
  assert.deepEqual(result, { success: true, value: '#C4,500ki' })
})

test('StackchanRuntimeAudio reports singing as unsupported for other SpeechPlayback providers', async () => {
  installBareSpecifierPackages()
  const { StackchanRuntimeAudio } = (await import('../runtime-audio.js')) as RuntimeAudioModule
  const testGlobal = globalThis as typeof globalThis & { trace?: (message: string) => void }
  testGlobal.trace = () => {}
  const runtime = new StackchanRuntimeAudio({
    speechPlayback: { stream: (_text, _volume, callback) => callback?.() },
  })

  try {
    const result = await runtime.sing('#C4,500ki')
    assert.equal(result.success, false)
    if (!result.success) assert.match(result.reason, /does not support singing/)
  } finally {
    delete testGlobal.trace
  }
})

test('StackchanRuntimeAudio forwards borrowed buffers to the target player', async () => {
  installBareSpecifierPackages()
  const { StackchanRuntimeAudio } = (await import('../runtime-audio.js')) as RuntimeAudioModule
  const buffer = new ArrayBuffer(4) as BorrowedAudioBuffer
  let forwarded: BorrowedAudioBuffer | undefined
  const speaker = {
    tone: async () => {},
    play: async (next: BorrowedAudioBuffer) => {
      forwarded = next
      return true
    },
  }

  const runtime = new StackchanRuntimeAudio({ speechPlayback: fakeSpeechPlayback(), speaker })

  assert.equal(await runtime.playAudio(buffer), true)
  assert.equal(forwarded, buffer)
})

test('StackchanRuntimeAudio reports unsupported playback as false', async () => {
  installBareSpecifierPackages()
  const { StackchanRuntimeAudio } = (await import('../runtime-audio.js')) as RuntimeAudioModule
  const buffer = new ArrayBuffer(4) as BorrowedAudioBuffer
  const runtimeWithoutSpeaker = new StackchanRuntimeAudio({ speechPlayback: fakeSpeechPlayback() })
  const runtimeUnsupported = new StackchanRuntimeAudio({
    speechPlayback: fakeSpeechPlayback(),
    speaker: {
      tone: async () => {},
      play: async () => false,
    },
  })

  assert.equal(await runtimeWithoutSpeaker.playAudio(buffer), false)
  assert.equal(await runtimeUnsupported.playAudio(buffer), false)
})

test('StackchanRuntimeAudio close stops the microphone and detaches SpeechPlayback callbacks', async () => {
  installBareSpecifierPackages()
  const { StackchanRuntimeAudio } = (await import('../runtime-audio.js')) as RuntimeAudioModule
  let stopped = false
  const microphone = {
    recording: false,
    start: () => {},
    stop: () => {
      stopped = true
    },
    record: async () => {
      throw new Error('not used')
    },
  }
  const speechPlayback = fakeSpeechPlayback()
  let mouthOpen = -1

  const runtime = new StackchanRuntimeAudio(
    { speechPlayback, microphone },
    { onMouthOpenChanged: (value) => (mouthOpen = value) },
  )
  runtime.close()

  assert.equal(stopped, true)
  const callbacks = speechPlayback as { onPlayed?: (volume: number) => void; onDone?: () => void }
  callbacks.onPlayed?.(2000)
  callbacks.onDone?.()
  assert.equal(mouthOpen, -1)
})

test('StackchanRuntimeAudio close detaches SpeechPlayback callbacks even when the microphone stop fails', async () => {
  installBareSpecifierPackages()
  const { StackchanRuntimeAudio } = (await import('../runtime-audio.js')) as RuntimeAudioModule
  const microphone = {
    recording: false,
    start: () => {},
    stop: () => {
      throw new Error('stop failure')
    },
    record: async () => {
      throw new Error('not used')
    },
  }
  const speechPlayback = fakeSpeechPlayback()
  let mouthOpen = -1

  const runtime = new StackchanRuntimeAudio(
    { speechPlayback, microphone },
    { onMouthOpenChanged: (value) => (mouthOpen = value) },
  )

  await assert.rejects(runtime.close(), /stop failure/)
  const callbacks = speechPlayback as { onPlayed?: (volume: number) => void; onDone?: () => void }
  callbacks.onPlayed?.(2000)
  callbacks.onDone?.()
  assert.equal(mouthOpen, -1)
})

test('StackchanRuntimeAudio stops WebRadio before starting other playback', async () => {
  installBareSpecifierPackages()
  const { StackchanRuntimeAudio } = (await import('../runtime-audio.js')) as RuntimeAudioModule
  let stops = 0
  const webRadio = {
    state: 'playing' as const,
    start: async () => {},
    stop: () => {
      stops += 1
    },
    setVolume: () => {},
  }
  const runtime = new StackchanRuntimeAudio({
    speechPlayback: fakeSpeechPlayback(),
    webRadio,
    speaker: { tone: async () => {}, play: async () => true },
  })

  await runtime.say('hello')
  await runtime.sing('#A4,20a')
  await runtime.tone(440, 20)
  await runtime.playAudio(new ArrayBuffer(2) as BorrowedAudioBuffer)
  assert.equal(stops, 4)
})

test('StackchanRuntimeAudio rejects WebRadio start while SpeechPlayback is busy', async () => {
  installBareSpecifierPackages()
  const { StackchanRuntimeAudio } = (await import('../runtime-audio.js')) as RuntimeAudioModule
  let complete: ((error?: unknown) => void) | undefined
  let radioStarts = 0
  const runtime = new StackchanRuntimeAudio({
    speechPlayback: { stream: (_text, _volume, callback) => (complete = callback) },
    webRadio: {
      state: 'idle',
      start: async () => {
        radioStarts += 1
      },
      stop: () => {},
      setVolume: () => {},
    },
  })

  const speech = runtime.say('hello')
  await expectAudioError(runtime.webRadio?.open({ url: 'https://example.test/radio.mp3' }), 'audio-busy')
  assert.equal(radioStarts, 0)
  complete?.()
  await speech
  await runtime.webRadio?.open({ url: 'https://example.test/radio.mp3' })
  assert.equal(radioStarts, 1)
})

test('StackchanRuntimeAudio stays busy until all overlapping playback completes', async () => {
  installBareSpecifierPackages()
  const { StackchanRuntimeAudio } = (await import('../runtime-audio.js')) as RuntimeAudioModule
  let finishTone: (() => void) | undefined
  let finishPlayback: (() => void) | undefined
  let radioStarts = 0
  const runtime = new StackchanRuntimeAudio({
    speechPlayback: fakeSpeechPlayback(),
    webRadio: {
      state: 'idle',
      start: async () => {
        radioStarts += 1
      },
      stop: () => {},
      setVolume: () => {},
    },
    speaker: {
      tone: () => new Promise<void>((resolve) => (finishTone = resolve)),
      play: () => new Promise<boolean>((resolve) => (finishPlayback = () => resolve(true))),
    },
  })

  const tone = runtime.tone(440, 20)
  const playback = runtime.playAudio(new ArrayBuffer(2) as BorrowedAudioBuffer)
  await expectAudioError(runtime.webRadio?.open({ url: 'https://example.test/radio.mp3' }), 'audio-busy')

  finishTone?.()
  await tone
  await expectAudioError(runtime.webRadio?.open({ url: 'https://example.test/radio.mp3' }), 'audio-busy')

  finishPlayback?.()
  await playback
  await runtime.webRadio?.open({ url: 'https://example.test/radio.mp3' })
  assert.equal(radioStarts, 1)
})

test('StackchanRuntimeAudio forwards completion of a standalone WebRadio stop', async () => {
  installBareSpecifierPackages()
  const { StackchanRuntimeAudio } = await import('../runtime-audio.js')
  let finishStop!: () => void
  const stopped = new Promise<void>((resolve) => {
    finishStop = resolve
  })
  const runtime = new StackchanRuntimeAudio({
    speechPlayback: fakeSpeechPlayback(),
    webRadio: {
      state: 'playing',
      async start() {},
      stop: () => stopped,
      setVolume() {},
    },
  })
  assert.ok(runtime.webRadio)
  const session = unwrap(await runtime.webRadio.open({ url: 'https://example.test/radio.mp3' }))
  const closing = session.close()
  assert.equal(closing, session.close())
  await expectAudioError(runtime.webRadio?.open({ url: 'https://example.test/next.mp3' }), 'audio-busy')
  finishStop()
  assert.equal((await closing).ok, true)
})

test('an older WebRadio handle cannot change or stop its replacement', async () => {
  installBareSpecifierPackages()
  const { StackchanRuntimeAudio } = await import('../runtime-audio.js')
  const replacement = Promise.withResolvers<void>()
  const volumes: number[] = []
  let stops = 0
  const runtime = new StackchanRuntimeAudio({
    speechPlayback: fakeSpeechPlayback(),
    webRadio: {
      state: 'playing',
      async start({ url }) {
        if (url === 'bad') throw new Error('Connection failed')
        if (url === 'second') await replacement.promise
      },
      stop() {
        stops++
      },
      setVolume(volume) {
        volumes.push(volume)
      },
    },
  })
  const radio = runtime.webRadio
  assert.ok(radio)
  await expectAudioError(radio.open({ url: 'bad' }), 'audio-failed')
  await expectAudioError(radio.open({ url: 'first', sampleRate: 8000 }), 'unsupported')
  const first = unwrap(await radio.open({ url: 'first' }))
  const opening = radio.open({ url: 'second' })
  first.setVolume(0.3)
  assert.ok((await first.close()).ok)
  assert.deepEqual(volumes, [])
  assert.equal(stops, 0)
  replacement.resolve()
  const second = unwrap(await opening)
  first.setVolume(0.1)
  assert.equal((await first.close()).ok, true)
  assert.equal(first.state, 'idle')
  assert.equal(second.state, 'playing')
  assert.equal(stops, 0)
  second.setVolume(0.2)
  assert.deepEqual(volumes, [0.2])
  assert.equal((await second.close()).ok, true)
  assert.equal(stops, 1)
  await runtime.close()
  await expectAudioError(radio.open({ url: 'after-close' }), 'context-closed')
})

test('StackchanRuntimeAudio close stops WebRadio', async () => {
  installBareSpecifierPackages()
  const { StackchanRuntimeAudio } = (await import('../runtime-audio.js')) as RuntimeAudioModule
  let stopped = false
  const runtime = new StackchanRuntimeAudio({
    speechPlayback: fakeSpeechPlayback(),
    webRadio: {
      state: 'playing',
      start: async () => {},
      stop: () => {
        stopped = true
      },
      setVolume: () => {},
    },
  })
  runtime.close()
  assert.equal(stopped, true)
})

test('Media and WebRadio share the owner and reject starts during speech, including stop callbacks', async () => {
  installBareSpecifierPackages()
  const { StackchanRuntimeAudio } = (await import('../runtime-audio.js')) as RuntimeAudioModule
  const modes: string[] = []
  let stopped = 0
  let completeSpeech: (() => void) | undefined
  let reentrant:
    | ReturnType<NonNullable<InstanceType<RuntimeAudioModule['StackchanRuntimeAudio']>['media']>['open']>
    | undefined
  const runtime = new StackchanRuntimeAudio({
    speechPlayback: {
      stream: (_text, _volume, callback) => {
        completeSpeech = () => callback?.()
      },
    },
    media: {
      async open(source: LiveMediaSource | FiniteMediaSource) {
        modes.push(source.mode)
        return deviceSession()
      },
      state: 'idle',
      progress: { position: 0, estimated: false, seekable: false },
      pause: () => {},
      resume: async () => {},
      seek: async () => {},
      async start() {},
      stop: () => {
        stopped++
        reentrant = runtime.media?.open({ url: 'https://example.test/', mode: 'finite' }, mediaOptions())
      },
      setVolume: () => {},
    },
  })
  await runtime.webRadio?.open({ url: 'https://example.test/' })
  await runtime.media?.open({ url: 'https://example.test/', mode: 'finite' }, mediaOptions())
  assert.deepEqual(modes, ['live', 'finite'])
  const speech = runtime.say('hello')
  await expectAudioError(reentrant, 'audio-busy')
  await expectAudioError(runtime.webRadio?.open({ url: 'https://example.test/' }), 'audio-busy')
  await expectAudioError(
    runtime.media?.open({ url: 'https://example.test/', mode: 'finite' }, mediaOptions()),
    'audio-busy',
  )
  completeSpeech?.()
  await speech
  assert.equal(stopped, 1)
})

test('media-backed radio and finite media close their own device sessions', async () => {
  installBareSpecifierPackages()
  const { StackchanRuntimeAudio } = await import('../runtime-audio.js')
  const stopped: string[] = []
  const runtime = new StackchanRuntimeAudio({
    speechPlayback: fakeSpeechPlayback(),
    media: {
      async open(source) {
        return {
          ...deviceSession(),
          state: 'playing' as const,
          async stop() {
            stopped.push(source.mode)
            if (source.mode === 'live') throw new Error('Stop failed')
          },
        }
      },
      state: 'idle',
      progress: deviceSession().progress,
      async start() {},
      pause() {},
      async resume() {},
      async seek() {},
      stop() {
        assert.fail('closing a handle must release its own session')
      },
      setVolume() {},
    },
  })
  const media = runtime.media
  assert.ok(media)
  assert.deepEqual(Object.keys(media), ['open'])
  const episode = unwrap(await media.open({ mode: 'finite', url: 'episode' }, mediaOptions()))
  assert.ok(runtime.webRadio)
  const radio = unwrap(await runtime.webRadio.open({ url: 'radio' }))
  assert.equal((await episode.close()).ok, true)
  assert.equal((await episode.close()).ok, true)
  assert.equal(radio.state, 'playing')
  await expectAudioError(radio.close(), 'audio-failed')
  assert.deepEqual(stopped, ['finite', 'live'])
})

test('shared saved volume controls SpeechPlayback, finite/live starts and the current stream without restarting it', async () => {
  installBareSpecifierPackages()
  const { StackchanRuntimeAudio } = (await import('../runtime-audio.js')) as RuntimeAudioModule
  const saved: number[] = [],
    speech: (number | undefined)[] = [],
    gains: number[] = [],
    starts: (number | undefined)[] = []
  let stops = 0
  const speaker = {
    volume: 0.35,
    tone: async (_hz: number, _duration: number, volume?: number) => {
      speech.push(volume)
    },
    play: async () => true,
  }
  const runtime = new StackchanRuntimeAudio({
    volume: 0.35,
    onVolumeChanged: (volume) => saved.push(volume),
    speechPlayback: {
      stream: (_text, volume, done) => {
        speech.push(volume)
        done?.()
      },
    },
    speaker,
    media: {
      async open(_source: LiveMediaSource | FiniteMediaSource, options: MediaOpenOptions) {
        starts.push(options.volume)
        return deviceSession()
      },
      state: 'idle',
      progress: { position: 0, estimated: false, seekable: false },
      pause() {},
      resume: async () => {},
      seek: async () => {},
      async start() {},
      stop() {
        stops++
      },
      setVolume(volume) {
        gains.push(volume)
      },
    },
  })
  assert.equal(runtime.volume, 0.35)
  assert.deepEqual(saved, [], 'loading a saved value does not quantize or persist it')
  await runtime.media?.open({ url: 'https://example.test/episode', mode: 'finite' }, mediaOptions())
  assert.equal(starts[0], 0.35 * 0.2)
  for (const volume of [1, 0.5, 0.25, 0, 0.5]) runtime.volume = volume
  assert.deepEqual(saved, [1, 0.5, 0.25, 0, 0.5])
  assert.deepEqual(gains, [0.2, 0.1, 0.05, 0, 0.1])
  assert.equal(starts.length, 1, 'volume changes do not reconnect or restart')
  assert.equal(stops, 0)
  assert.equal(speaker.volume, 0.5)
  await runtime.webRadio?.open({ url: 'https://example.test/live' })
  assert.equal(starts[1], 0.1)
  await runtime.say('local speech')
  runtime.volume = 0
  await runtime.say('muted speech')
  runtime.volume = 0.25
  await runtime.tone(440, 20)
  assert.deepEqual(speech, [0.5, 0, 0.25])
  await runtime.say('explicit caller override', 0.12)
  assert.equal(speech.at(-1), 0.12)
  assert.throws(() => {
    runtime.volume = Number.NaN
  }, /Volume/)
  assert.throws(() => {
    runtime.volume = 2
  }, /Volume/)
  assert.equal(runtime.volume, 0.25)
})

test('shared volume supports a speaker without mutable volume, as used by WASM', async () => {
  installBareSpecifierPackages()
  const { StackchanRuntimeAudio } = (await import('../runtime-audio.js')) as RuntimeAudioModule
  let received: number | undefined
  const speaker = Object.freeze({
    tone: async (_hz: number, _duration: number, volume?: number) => {
      received = volume
    },
    play: async () => true,
  })
  const runtime = new StackchanRuntimeAudio({ speechPlayback: fakeSpeechPlayback(), speaker })

  runtime.volume = 0.25
  assert.equal(runtime.volume, 0.25)
  await runtime.tone(440, 20)
  assert.equal(received, 0.25)
})

test('exclusive media ownership preserves shared volume without starting audio until release', async () => {
  installBareSpecifierPackages()
  const { StackchanRuntimeAudio } = (await import('../runtime-audio.js')) as RuntimeAudioModule
  const controls: string[] = []
  const starts: (number | undefined)[] = [],
    gains: number[] = [],
    spoken: (number | undefined)[] = []
  const runtime = new StackchanRuntimeAudio({
    volume: 0.35,
    speechPlayback: {
      stream(_text, volume, done) {
        spoken.push(volume)
        done?.()
      },
    },
    media: {
      async open(source: LiveMediaSource | FiniteMediaSource, options: MediaOpenOptions) {
        starts.push(options.volume)
        if (source.mode === 'live') return deviceSession()
        return {
          state: 'paused' as const,
          progress: { position: 0, estimated: false, seekable: true },
          done: Promise.resolve('stopped' as const),
          async stop() {},
          setVolume() {},
          async pause() {},
          async resume() {
            controls.push('resume')
          },
          async seek(seconds: number) {
            controls.push(`seek ${seconds}`)
          },
        }
      },
      state: 'idle',
      progress: { position: 0, estimated: false, seekable: false },
      pause() {},
      resume: async () => {},
      seek: async () => {},
      stop() {},
      async start() {},
      setVolume(volume) {
        gains.push(volume)
      },
    },
  })
  assert.ok(runtime.media)
  const opened = await runtime.media.open(
    { mode: 'finite', url: 'http://example.test/episode' },
    { signal: new AbortController().signal },
  )
  const session = unwrap(opened)
  assert.deepEqual(starts, [0.35 * 0.2])
  const release = await runtime.acquireExclusive()
  runtime.volume = 0.25
  await expectAudioError(
    runtime.media?.open({ url: 'http://example.test/episode', mode: 'finite' }, mediaOptions()),
    'audio-busy',
  )
  await expectAudioError(runtime.webRadio?.open({ url: 'http://example.test/live' }), 'audio-busy')
  await assert.rejects(session.resume(), /audio busy/)
  await assert.rejects(session.seek(10), /audio busy/)
  assert.deepEqual(controls, [])
  assert.equal((await runtime.say('reserved')).success, false)
  assert.deepEqual(spoken, [])
  assert.deepEqual(gains, [0.25 * 0.2])
  assert.equal(starts.length, 1, 'changing volume cannot claim exclusive audio')
  release()
  release()
  await runtime.media?.open({ url: 'http://example.test/episode', mode: 'finite' }, mediaOptions())
  await runtime.webRadio?.open({ url: 'http://example.test/live' })
  await runtime.say('released')
  assert.deepEqual(starts, [0.35 * 0.2, 0.25 * 0.2, 0.25 * 0.2])
  assert.deepEqual(spoken, [0.25])
  await session.resume()
  await session.seek(10)
  assert.deepEqual(controls, ['resume', 'seek 10'])
  await runtime.close()
  await assert.rejects(session.seek(30), /context is closed/)
  assert.deepEqual(controls, ['resume', 'seek 10'])
})

test('lazy TTS is not initialized by exclusive conversations or replacement', async () => {
  installBareSpecifierPackages()
  const { StackchanRuntimeAudio, lazySpeechPlayback } = await import('../runtime-audio.js')
  let attempts = 0
  const lazy = lazySpeechPlayback(() => {
    attempts++
    throw new Error('unavailable TTS')
  })
  const runtime = new StackchanRuntimeAudio({ speechPlayback: lazy })
  const release = await runtime.acquireExclusive()
  release()
  assert.equal(runtime.setSpeechPlayback(fakeSpeechPlayback()), lazy)
  assert.equal((await runtime.say('explicit')).success, true)
  runtime.close()
  assert.equal(attempts, 0)
})

test('closing the audio context cancels active lazy speech and closes the mouth', async () => {
  installBareSpecifierPackages()
  const { StackchanRuntimeAudio, lazySpeechPlayback } = await import('../runtime-audio.js')
  const levels: number[] = []
  let finish: ((error?: unknown) => void) | undefined
  const lazy = lazySpeechPlayback(
    (): SpeechPlayback => ({
      stream(_text, _volume, callback) {
        finish = callback
        this.onPlayed?.(2000)
      },
      cancel() {
        this.onDone?.()
        finish?.(new Error('cancelled'))
      },
    }),
  )
  const runtime = new StackchanRuntimeAudio(
    { speechPlayback: lazy },
    { onMouthOpenChanged: (value) => levels.push(value) },
  )
  const speaking = runtime.say('first')
  await runtime.close()
  assert.equal((await speaking).success, false)
  assert.deepEqual(levels, [1, 0])
})

test('lazy TTS initializes once and forwards current listeners', async () => {
  installBareSpecifierPackages()
  const { lazySpeechPlayback } = await import('../runtime-audio.js')
  let attempts = 0
  const player: SpeechPlayback = fakeSpeechPlayback()
  const lazy = lazySpeechPlayback(() => {
    attempts++
    return player
  })
  const levels: number[] = []
  let done = 0
  lazy.onPlayed = (power) => levels.push(power)
  lazy.onDone = () => done++
  lazy.stream('first')
  player.onPlayed?.(100)
  player.onDone?.()
  lazy.onPlayed = (power) => levels.push(power * 2)
  lazy.streamKoe?.('second')
  player.onPlayed?.(100)
  assert.equal(attempts, 1)
  assert.deepEqual(levels, [100, 200])
  assert.equal(done, 1)
})

test('lazy TTS reports initialization failure on use and supports retry', async () => {
  installBareSpecifierPackages()
  const { lazySpeechPlayback } = await import('../runtime-audio.js')
  let attempts = 0
  const lazy = lazySpeechPlayback(() => {
    if (++attempts === 1) throw new Error('unavailable TTS')
    return { stream: (_text, _volume, callback) => callback?.() }
  })
  assert.throws(() => lazy.stream('first'), /unavailable TTS/)
  let completed = false
  lazy.stream('retry', 0.5, () => {
    completed = true
  })
  assert.equal(completed, true)
  assert.equal(attempts, 2)
  assert.throws(() => lazy.streamKoe?.('song'), /does not support singing/)
})

test('lazy speaker playback keeps its lease path after replacement and restoration', async () => {
  installBareSpecifierPackages()
  const { StackchanRuntimeAudio, lazySpeechPlayback } = await import('../runtime-audio.js')
  const levels: number[] = []
  const kinds: string[] = []
  let created = 0
  const speaker = {
    id: 'speaker',
    runtime: {
      async acquire() {
        throw new Error('unused')
      },
      async acquirePlayback() {
        throw new Error('unused')
      },
    },
  }
  const lazy = lazySpeechPlayback(() => {
    created++
    return {
      playUtterance(value, kind, _text, _gain, onLevel) {
        assert.equal(value, speaker)
        kinds.push(kind)
        onLevel({ direction: 'output', value: 1000 / 32768 })
        return { done: Promise.resolve(), async close() {} }
      },
    }
  })
  const runtime = new StackchanRuntimeAudio(
    { speechPlayback: lazy },
    { getVoiceSpeaker: () => speaker, onMouthOpenChanged: (value) => levels.push(value) },
  )
  const old = runtime.setSpeechPlayback(fakeSpeechPlayback())
  runtime.setSpeechPlayback(old)
  assert.equal(created, 0)
  assert.deepEqual(await runtime.say('hello'), { success: true, value: 'hello' })
  assert.deepEqual(await runtime.sing('ki'), { success: true, value: 'ki' })
  assert.equal(created, 1)
  assert.deepEqual(kinds, ['text', 'koe'])
  assert.deepEqual(levels, [0.5, 0, 0.5, 0])
  await runtime.close()
})

test('runtime shutdown waits for the utterance and reports its teardown error', async () => {
  installBareSpecifierPackages()
  const { StackchanRuntimeAudio } = await import('../runtime-audio.js')
  let finish!: () => void
  const stopped = new Promise<void>((resolve) => {
    finish = resolve
  })
  let closeStarted!: () => void
  const closingUtterance = new Promise<void>((resolve) => {
    closeStarted = resolve
  })
  const failure = new Error('speaker close failed')
  const runtime = new StackchanRuntimeAudio(
    {
      speaker: {
        async tone() {},
        async play() {
          return true
        },
      },
      webRadio: { state: 'idle', async start() {}, stop() {}, setVolume() {} },
      speechPlayback: {
        playUtterance() {
          const done = stopped.then(() => {
            throw failure
          })
          return {
            done,
            close() {
              closeStarted()
              return done
            },
          }
        },
      },
    },
    {
      getVoiceSpeaker: () => ({
        id: 'speaker',
        runtime: {
          async acquire() {
            throw new Error('unused')
          },
          async acquirePlayback() {
            throw new Error('unused')
          },
        },
      }),
    },
  )
  const speech = runtime.say('test')
  assert.throws(() => runtime.acquireExclusive(), /audio busy/)
  await assert.rejects(runtime.record(), /audio busy/)
  await assert.rejects(runtime.tone(440, 20), /audio busy/)
  await assert.rejects(runtime.playAudio(new ArrayBuffer(2) as BorrowedAudioBuffer), /audio busy/)
  await expectAudioError(runtime.webRadio?.open({ url: 'https://example.test/live' }), 'audio-busy')
  const closing = runtime.close()
  await closingUtterance
  assert.deepEqual(await runtime.sing('busy'), { success: false, reason: 'audio busy' })
  finish()
  await assert.rejects(closing, failure)
  assert.deepEqual(await speech, { success: false, reason: 'Error: speaker close failed' })
})

test('a failed standalone WebRadio replacement keeps the playing station closable', async () => {
  installBareSpecifierPackages()
  const { StackchanRuntimeAudio } = await import('../runtime-audio.js')
  let station: string | undefined
  const runtime = new StackchanRuntimeAudio({
    speechPlayback: fakeSpeechPlayback(),
    webRadio: {
      get state() {
        return station ? 'playing' : 'idle'
      },
      async start({ url }) {
        if (new URL(url).protocol !== 'https:') throw new Error('Invalid station URL')
        station = url
      },
      stop() {
        station = undefined
      },
      setVolume() {},
    },
  })
  const radio = runtime.webRadio
  assert.ok(radio)
  const url = 'https://example.test/first'
  const first = unwrap(await radio.open({ url }))
  await expectAudioError(radio.open({ url: 'ftp://example.test/bad' }), 'audio-failed')
  assert.equal(first.state, 'playing')
  assert.equal(station, url)
  assert.equal((await first.close()).ok, true)
  assert.equal(station, undefined)
})
