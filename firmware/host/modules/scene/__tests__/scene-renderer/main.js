import { SimpleFace } from 'behaviors/face'
import { createFaceState, Emotion } from 'face-state'
import { FaceView } from 'face-view'
import { Application, Content } from 'piu/MC'
import { createRuntimeScene } from 'scene-runtime'
import { assert, equal } from 'testing/assert'
import Timer from 'timer'

const view = new FaceView({ face: new SimpleFace({ motions: [] }) })
const active = new Set()
const external = new Content()
const base = createFaceState()
let emotion
let neckLease = 0
let ownsNeck = true
let neckUpdates = 0
const runtime = createRuntimeScene({
  getOverlayPort: () => ({
    addEffect(content) {
      active.add(content)
      view.behavior.addEffect(content)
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
        ack()
      },
      () => {
        neckLease--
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
  assert((await faceOnly.play()).ok, 'visual Scene plays without neck support')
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
  assert((await scene.play()).ok, 'initial neck and visual output applied')
  equal(emotion, Emotion.HAPPY, 'expression layer set')
  equal(neckUpdates, 1, 'initial neck changes only once')
  equal(active.size, 3, 'owned effect, hand and prop layers')
  const heart = [...active].find((layer) => layer.name === 'Emoticon:heart')
  assert(heart?.first, 'real Emoticon Port mounted')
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
  const delayed = runtime.create({
    durationMs: 250,
    cues: [
      { atMs: 0, frame: { expression: Emotion.HAPPY } },
      { atMs: 120, frame: { neck: { yaw: 0.1, pitch: -0.25 } } },
    ],
  }).value
  const previousUpdates = neckUpdates
  assert((await delayed.play()).ok, 'delayed-neck timeline starts with only visuals')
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
  trace('PASS: scene renderer drives neck, expression, effect, hands, prop and cleanup\n')
  trace('@@STACKCHAN_TEST:PASS@@\n')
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
