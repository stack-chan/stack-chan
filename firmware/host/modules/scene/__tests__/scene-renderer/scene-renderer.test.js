import { SimpleFace } from 'behaviors/face'
import { Emoticon } from 'effects/emoticon'
import { createFaceState, Emotion } from 'face-state'
import { FaceView } from 'face-view'
import { MotionController } from 'motion-controller'
import { Application, Content } from 'piu/MC'
import sceneDemo from 'scene-demo'
import { createRuntimeScene } from 'scene-runtime'
import { assert, equal } from 'testing/assert'
import Time from 'time'
import Timer from 'timer'

const view = new FaceView({ face: new SimpleFace({ motions: [] }) })
const active = new Set()
const external = new Content()
const base = createFaceState()
let emotion
let neckLease = 0
let ownsNeck = true
let neckUpdates = 0
let neckCommandAt = 0
let neckReleaseAt = 0
const runtime = createRuntimeScene({
  getOverlayPort: () => ({
    addEffect(content, key) {
      active.add(content)
      view.behavior.addEffect(content, key)
    },
    removeEffect(content) {
      active.delete(content)
      view.behavior.removeEffect(content)
    },
  }),
  openSceneExpression() {
    const apply = (value) => {
      emotion = value
      base.emotion = emotion ?? Emotion.NEUTRAL
      view.behavior.onFaceUpdate(view, base)
    }
    return { set: apply, close: () => apply(undefined) }
  },
  withTemporaryTorque(move, close) {
    neckLease++
    move(
      (pose, duration, ack) => {
        equal(pose.rotation.y, 0.1, 'scene applies authored neck pose in radians')
        equal(pose.rotation.p, -0.25, 'scene applies authored pitch in radians')
        assert(duration > 0, 'scene cannot request an instantaneous servo step')
        neckUpdates++
        neckCommandAt = Time.ticks
        ack()
      },
      () => {
        neckLease--
        neckReleaseAt = Time.ticks
        close()
      },
      () => {
        if (!ownsNeck) throw { code: 'motion-ownership-lost' }
      },
    )
  },
})

async function verify() {
  view.behavior.addEffect(external)
  const faceOnly = runtime.create({ expression: Emotion.HAPPY }).value
  assert((await faceOnly.start()).ok, 'visual Scene plays without neck support')
  equal(neckLease, 0, 'visual Scene never takes temporary torque')
  equal(neckUpdates, 0, 'visual Scene never sends a neck command')
  assert((await faceOnly.stop()).ok, 'visual Scene releases its expression')
  const result = runtime.create({
    durationMs: 1000,
    cues: [
      {
        atMs: 0,
        frame: {
          neck: { yaw: 0.1, pitch: -0.25 },
          expression: Emotion.HAPPY,
          effect: 'heart',
          hands: { left: { shape: 'open', pose: { position: { x: 65, y: 157 }, rotation: { r: 0 } } } },
          object: { x: 68, y: 130, width: 29, height: 18, color: 0xff6600 },
        },
      },
      { atMs: 500, frame: { expression: null, effect: 'tear', hands: null, object: null } },
    ],
  })
  assert(result.ok, 'timeline creates')
  const scene = result.value
  const externalHeart = new Emoticon({ key: 'heart' })
  view.behavior.addEffect(externalHeart)
  assert((await scene.start()).ok, 'initial neck and visual output applied')
  equal(emotion, Emotion.HAPPY, 'expression layer set')
  equal(neckUpdates, 1, 'initial neck changes only once')
  equal(active.size, 3, 'owned effect, hand and prop layers')
  const heart = [...active].find((layer) => layer.name === 'Emoticon:heart')
  assert(heart?.first && heart.container, 'real Emoticon Port mounted')
  assert(externalHeart.container != null, 'Scene heart does not evict an existing heart')
  const newerHeart = new Emoticon({ key: 'heart' })
  view.behavior.addEffect(newerHeart)
  assert(!externalHeart.container && newerHeart.container, 'ordinary effect replacement is unchanged')
  assert(heart.container != null, 'an independent heart cannot detach the Scene heart')
  assert(!heart.first.running, 'Emoticon is slaved to the scene clock')
  const hands = [...active].find((layer) => layer.name === 'hands')
  assert(hands?.behavior?.leftState.visible, 'real hands renderer displays left hand')
  await new Promise((resolve) => Timer.set(resolve, 50))
  assert((await scene.pause()).ok, 'pause succeeds')
  assert((await scene.seekTo(600)).ok, 'seek applies only target frame')
  equal(emotion, undefined, 'released expression reveals base')
  equal(neckUpdates, 1, 'seeking unchanged neck does not send another command')
  assert(!hands.behavior.leftState.visible, 'seek clears released hand track')
  assert(!heart.container, 'seek removes old effect')
  const tear = [...active].find((layer) => layer.name === 'Emoticon:tear')
  assert(tear?.first && !tear.first.running, 'seek creates the new effect at scene time')
  await new Promise((resolve) => Timer.set(resolve, 50))
  assert((await scene.stop()).ok, 'stop succeeds')
  equal(active.size, 0, 'stop removes only scene layers')
  equal(neckLease, 0, 'stop releases temporary torque lease')
  assert(external.container != null, 'unrelated overlay survives')
  assert(newerHeart.container != null, 'stop leaves the independent same-kind effect mounted')
  view.behavior.removeEffect(newerHeart)
  const delayed = runtime.create({
    durationMs: 250,
    cues: [
      { atMs: 0, frame: { expression: Emotion.HAPPY } },
      { atMs: 120, frame: { neck: { yaw: 0.1, pitch: -0.25 } } },
    ],
  }).value
  const previousUpdates = neckUpdates
  assert((await delayed.start()).ok, 'delayed-neck timeline starts with only visuals')
  equal(neckLease, 0, 'no torque is acquired before the first neck cue')
  await new Promise((resolve) => Timer.set(resolve, 140))
  equal(neckLease, 1, 'playback acquires torque when it reaches the first neck cue')
  equal(neckUpdates, previousUpdates + 1, 'the authored first neck pose is sent once')
  assert((await delayed.pause()).ok, 'pause the timeline')
  assert((await delayed.seekTo(10)).ok, 'seek before the first neck cue')
  equal(neckLease, 0, 'seeking before the first neck cue releases torque')
  equal(neckUpdates, previousUpdates + 1, 'backward seek sends no stale or compensating neck pose')
  assert((await delayed.seekTo(160)).ok, 'seek back into the neck track')
  equal(neckLease, 1, 'forward seek reacquires torque for the target')
  equal(neckUpdates, previousUpdates + 2, 'forward seek applies the target neck pose')
  assert((await delayed.stop()).ok)

  assert((await scene.seekTo(325)).ok, 'a stopped scene can be reopened')
  ownsNeck = false
  const superseded = await scene.seekTo(325)
  equal(superseded.error?.cause?.code, 'motion-ownership-lost', 'same-pose seek detects supersession')
  equal(neckUpdates, previousUpdates + 3, 'lost ownership never overwrites the newer pose')
  equal(neckLease, 0, 'superseded scene releases its own torque')
  const oneShot = runtime.create({
    durationMs: 40,
    cues: [{ atMs: 0, frame: { neck: { yaw: 0.1, pitch: -0.25 }, effect: 'heart', expression: Emotion.HAPPY } }],
  }).value
  ownsNeck = true
  assert((await oneShot.play()).ok, 'one-shot waits for completion')
  equal(neckLease, 0, 'play has released its torque lease')
  assert(Time.delta(neckCommandAt, neckReleaseAt) >= 145, 'finishing allows commanded travel before releasing torque')
  equal(active.size, 0, 'play has removed its layers')
  equal(emotion, undefined, 'play has released expression')
  assert(external.container != null, 'play leaves independent overlays mounted')
  await verifyOverlayOrder()
  await verifyNeckContentionAndShutdown()
  await verifyLayeredObject()
  await verifySceneExample()
  trace('PASS: scene renderer drives neck, expression, effect, hands, prop and cleanup\n')
  trace('@@STACKCHAN_TEST:PASS@@\n')
}

async function verifyOverlayOrder() {
  const timeline = {
    durationMs: 1000,
    cues: [
      { atMs: 0, frame: { object: { x: 0, y: 0, width: 320, height: 240, color: 0xff6600 } } },
      { atMs: 100, frame: { effect: 'heart' } },
    ],
  }
  const effectIsBelowObject = () => {
    const heart = [...active].find((layer) => layer.name === 'Emoticon:heart')
    const object = [...active].find((layer) => layer !== heart)
    assert(heart?.container && heart.container === object?.container, 'both overlays share a stacking context')
    return heart.next === object
  }
  const playing = runtime.create(timeline).value
  assert((await playing.start()).ok)
  await new Promise((resolve) => Timer.set(resolve, 150))
  assert((await playing.pause()).ok)
  const sequentialOrder = effectIsBelowObject()
  assert((await playing.stop()).ok)

  const seeking = runtime.create(timeline).value
  assert((await seeking.seekTo(100)).ok)
  equal(effectIsBelowObject(), sequentialOrder, 'playback and direct seek stack overlapping overlays in the same order')
  assert((await seeking.stop()).ok)
}

async function verifyNeckContentionAndShutdown() {
  let moveCount = 0
  let layerCount = 0
  let torqueOff = 0
  let torqueReady
  let releaseFailure
  const driver = {
    applyRotation(_rotation, _duration, done) {
      moveCount++
      done()
    },
    getRotation(done) {
      done({ success: true, value: { y: 0, p: 0, r: 0 } })
    },
    setTorque(enabled, done) {
      if (enabled && torqueReady) torqueReady(done)
      else {
        if (!enabled) torqueOff++
        done(enabled ? undefined : releaseFailure)
      }
    },
  }
  const controller = new MotionController({ driver }, { isPaused: () => true })
  const makeRuntime = () =>
    createRuntimeScene({
      getOverlayPort: () => ({
        addEffect(effect, key) {
          view.behavior.addEffect(effect, key)
          layerCount++
        },
        removeEffect(effect) {
          view.behavior.removeEffect(effect)
          layerCount--
        },
      }),
      openSceneExpression() {
        throw new Error('no expression expected')
      },
      withTemporaryTorque: controller.withTemporaryTorque.bind(controller),
    })
  const sceneRuntime = makeRuntime()
  const frame = { neck: { yaw: 0.1, pitch: -0.25 }, effect: 'heart' }
  const scene = sceneRuntime.create(frame).value
  let existingRelease
  controller.withTemporaryTorque(
    (_move, release) => {
      existingRelease = release
    },
    () => {},
  )
  assert(existingRelease, 'another motion owns torque before the scene starts')
  equal((await scene.start()).error?.code, 'busy', 'motion contention is a recoverable busy result')
  equal(scene.status, 'idle', 'busy scene does not transition to failed')
  equal(moveCount, 0, 'blocked Scene did not send a rotation')
  equal(layerCount, 0, 'blocked Scene did not touch overlays')
  equal(torqueOff, 0, 'blocked Scene did not release another owner')
  existingRelease()
  assert((await scene.start()).ok, 'same scene can retry once motion owner releases')
  equal(moveCount, 1, 'retry moves once')
  equal(layerCount, 1, 'retry presents its effect')
  assert((await scene.stop()).ok)
  equal(torqueOff, 2, 'both successful owners released torque once')
  equal(layerCount, 0, 'retry effect is removed on stop')

  const expiring = sceneRuntime.create({
    durationMs: 60,
    cues: [{ atMs: 10, frame: { neck: frame.neck } }],
  }).value
  const acquiring = new Promise((resolve) => {
    torqueReady = resolve
  })
  const expired = expiring.play()
  const acknowledge = await acquiring
  await new Promise((resolve) => Timer.set(resolve, 70))
  acknowledge()
  assert((await expired).ok, 'expiration while acquiring torque completes playback')
  equal(expiring.status, 'finished', 'expired scene finishes')
  equal(moveCount, 1, 'expired neck cue never sends a rotation')
  equal(torqueOff, 3, 'expired scene releases acquired torque')
  torqueReady = undefined

  const superseded = sceneRuntime.create({
    durationMs: 2000,
    cues: [{ atMs: 0, frame: { neck: frame.neck } }],
  }).value
  assert((await superseded.start()).ok, 'neck-only scene starts')
  controller.setPose({ rotation: { y: 0, p: 0, r: 0 } }, undefined, () => {})
  await new Promise((resolve) => Timer.set(resolve, 120))
  equal(superseded.lastError?.cause?.code, 'motion-ownership-lost', 'neck-only scene detects supersession between cues')
  equal(moveCount, 3, 'only the initial and superseding rotations are sent')
  equal(torqueOff, 4, 'superseded scene releases its torque promptly')
  assert((await scene.start()).ok, 'superseded scene releases active ownership')
  assert((await scene.stop()).ok)

  const closingRuntime = makeRuntime()
  const pending = closingRuntime.create(frame).value
  const enabling = new Promise((resolve) => {
    torqueReady = resolve
  })
  const playback = pending.play()
  const torqueEnabled = await enabling
  const closing = closingRuntime.close()
  torqueEnabled()
  equal((await playback).error?.code, 'closed', 'playback reports closure during async torque enable')
  assert((await closing).ok, 'runtime closes after the pending torque lease releases')
  equal(moveCount, 4, 'closing before enable completed prevented any new rotation')
  equal(layerCount, 0, 'closing while enable pending did not publish an effect')
  equal(torqueOff, 6, 'the pending lease released its torque')

  const failingRuntime = makeRuntime()
  const failing = failingRuntime.create(frame).value
  const waiting = new Promise((resolve) => {
    torqueReady = resolve
  })
  const interrupted = failing.play()
  const enable = await waiting
  const interruptedClose = failingRuntime.close()
  const otherClose = failingRuntime.close()
  releaseFailure = new Error('driver refused torque off')
  enable()
  equal((await interrupted).error?.cause, releaseFailure, 'play reports the failed emergency release')
  equal((await interruptedClose).error?.cause, releaseFailure, 'runtime reports failed torque release')
  equal((await otherClose).error?.cause, releaseFailure, 'concurrent close sees the same result')
  equal((await failingRuntime.close()).error?.cause, releaseFailure, 'repeat close cannot claim release succeeded')
  equal(torqueOff, 7, 'failed release is not attempted twice')
  equal(moveCount, 4, 'teardown failure still prevented any new rotation')
  equal(layerCount, 0, 'teardown failure still did not publish an effect')
}

async function verifyLayeredObject() {
  const object = {
    x: 12,
    y: 8,
    width: 16,
    height: 16,
    layers: [
      { texture: 'hands-outer-mask.png', sourceX: 76, sourceY: 0, color: 0x789abc },
      { texture: 'hands-inner-mask.png', sourceX: 152, sourceY: 76, color: 'secondary' },
    ],
  }
  const result = runtime.create({ object })
  assert(result.ok && (await result.value.start()).ok, 'loads both atlas regions')
  const [port] = active
  port.delegate('onFaceSkin', { primaryColor: 0x102030, secondaryColor: 0x123456 })
  const draws = []
  port.behavior.onDraw({ drawTexture: (_texture, ...args) => draws.push(args.join(',')) })
  equal(
    draws.join('|'),
    '#789abc,12,8,76,0,16,16|#123456,12,8,152,76,16,16',
    'draws ordered regions with fixed and face palette colors',
  )
  await result.value.stop()
  equal(active.size, 0, 'stop removes layered object')
  object.layers[1].sourceY = 9999
  const invalid = runtime.create({ object }).value
  equal((await invalid.start()).error?.code, 'output-failed', 'rejects regions beyond a loaded texture')
  equal(active.size, 0, 'a failed texture region leaves no overlay')
}

async function verifySceneExample() {
  let notice = ''
  const ui = {
    showBalloon(text) {
      notice = text
      return {
        [Symbol.dispose]: () => {
          notice = ''
        },
      }
    },
  }
  const log = { info() {} }
  await sceneDemo.onContextCreated({ ui, log, input: { button: {} } }, {})
  equal(notice, 'Top touch is not available on this device.', 'Scene example explains missing touch support')
  await sceneDemo.onClose()
  equal(notice, '', 'closing removes the missing-touch notice')

  let onTouch
  const input = {
    button: {},
    touchPanel: {
      subscribe(listener) {
        onTouch = listener
        return () => {
          onTouch = undefined
        }
      },
    },
  }
  await sceneDemo.onContextCreated({ ui, log, input, scene: runtime }, {})
  assert(onTouch, 'Scene example subscribes to touch')
  equal(active.size, 0, 'Scene example waits for a tap')
  onTouch({ tap: true })
  await new Promise((resolve) => Timer.set(resolve, 50))
  equal(emotion, Emotion.HAPPY, 'tap starts the authored expression')
  assert(
    [...active].some((layer) => layer.name === 'Emoticon:heart'),
    'tap renders the authored heart',
  )
  await sceneDemo.onClose()
  equal(onTouch, undefined, 'closing unsubscribes from touch')
  equal(active.size, 0, 'closing stops playback and removes the heart')
  equal(emotion, undefined, 'closing releases the expression')
}

export default new Application(null, {
  contents: [view],
  displayListLength: 2047,
  Behavior: class extends Behavior {
    onDisplaying() {
      verify().catch((error) => {
        trace(`Scene renderer failed: ${error.stack ?? error}\n`)
        throw error
      })
    }
  },
})
