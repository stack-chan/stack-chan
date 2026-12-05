const sceneEngineSize = native('xs_sc_scene_engine_size')
const sceneDescSize = native('xs_sc_scene_desc_size')
const sceneStepOutSize = native('xs_sc_scene_step_out_size')
const sceneInit = native('xs_sc_scene_init')
const sceneReset = native('xs_sc_scene_reset')
const sceneDescInit = native('xs_sc_scene_desc_init')
const sceneDescAddSegment = native('xs_sc_scene_desc_add_segment')
const sceneDescAddEvent = native('xs_sc_scene_desc_add_event')
const sceneDescAddLightStep = native('xs_sc_scene_desc_add_light_step')
const sceneStart = native('xs_sc_scene_start')
const sceneCancel = native('xs_sc_scene_cancel')
const sceneCancelOwner = native('xs_sc_scene_cancel_owner')
const sceneStep = native('xs_sc_scene_step')
const sceneOutActiveResources = native('xs_sc_scene_out_active_resources')
const sceneOutExclusiveActive = native('xs_sc_scene_out_exclusive_active')
const sceneOutCmdCount = native('xs_sc_scene_out_cmd_count')
const sceneOutEventCount = native('xs_sc_scene_out_event_count')
const sceneOutSampleActive = native('xs_sc_scene_out_sample_active')
const sceneOutSampleMode = native('xs_sc_scene_out_sample_mode')
const sceneOutSampleSceneId = native('xs_sc_scene_out_sample_scene_id')
const sceneOutSampleValue = native('xs_sc_scene_out_sample_value')
const sceneOutCmdTrackId = native('xs_sc_scene_out_cmd_track_id')
const sceneOutCmdSceneId = native('xs_sc_scene_out_cmd_scene_id')
const sceneOutCmdRemainingMs = native('xs_sc_scene_out_cmd_remaining_ms')
const sceneOutCmdValue = native('xs_sc_scene_out_cmd_value')
const sceneOutEventSceneId = native('xs_sc_scene_out_event_scene_id')
const sceneOutEventOffset = native('xs_sc_scene_out_event_offset_ms')
const sceneOutEndedCount = native('xs_sc_scene_out_ended_count')
const sceneOutEndedSceneId = native('xs_sc_scene_out_ended_scene_id')
const sceneOutEndedReason = native('xs_sc_scene_out_ended_reason')
const sceneOutEventKind = native('xs_sc_scene_out_event_kind')
const sceneOutEventPayload = native('xs_sc_scene_out_event_payload')
const sceneOutLightActive = native('xs_sc_scene_out_light_active')
const sceneOutLightChanged = native('xs_sc_scene_out_light_changed')
const sceneOutLightPattern = native('xs_sc_scene_out_light_pattern')
const sceneOutLightSceneId = native('xs_sc_scene_out_light_scene_id')
const sceneOutLightR = native('xs_sc_scene_out_light_r')
const sceneOutLightG = native('xs_sc_scene_out_light_g')
const sceneOutLightB = native('xs_sc_scene_out_light_b')
const sceneOutLightHue = native('xs_sc_scene_out_light_hue')

const RES_NECK = 1 << 0
const RES_EXPRESSION = 1 << 1
const RES_LIGHT = 1 << 4
const RES_AUDIO = 1 << 5
const LANE_IDLE = 0
const LANE_ACTIVITY = 1
const LANE_REACTION = 2
const POLICY_REPLACE = 0
const POLICY_REJECT = 1
const END_COMPLETED = 0
const END_CANCELLED = 1
const END_REPLACED = 2
const MODE_POS_ABS = 0
const MODE_POS_REL = 1
const MODE_VELOCITY = 2
const CURVE_STEP = 0
const CURVE_LINEAR = 1
const CURVE_COSINE_IN_OUT = 3
const LIGHT_SOLID = 1
const LIGHT_FADE = 5
const HUE_SHORTEST = 0

function assert(cond, msg) {
  if (!cond) throw new Error(msg)
}

const eng = new ArrayBuffer(sceneEngineSize())
const desc = new ArrayBuffer(sceneDescSize())
const out = new ArrayBuffer(sceneStepOutSize())
sceneInit(eng)

// Partial channel override + zero-drift remaining_ms + cosine curve
sceneDescInit(desc, 1, RES_NECK, 500, LANE_ACTIVITY, POLICY_REPLACE, 0)
assert(sceneDescAddSegment(desc, 0, 0, 500, MODE_POS_ABS, CURVE_COSINE_IN_OUT, 1.0) === 1, 'add neck seg')
assert(sceneDescAddEvent(desc, 100, 7, 42) === 1, 'add event')
const actId = sceneStart(eng, desc, 0)
assert(actId === 1, 'actId == 1')

sceneDescInit(desc, 2, RES_EXPRESSION, 200, LANE_REACTION, POLICY_REPLACE, 0)
assert(sceneDescAddSegment(desc, 2, 0, 200, MODE_POS_ABS, CURVE_LINEAR, 0.8) === 1, 'add expr seg')
const reactId = sceneStart(eng, desc, 0)
assert(reactId === 2, 'reactId == 2')

// Same-lane REJECT on overlapping resource
sceneDescInit(desc, 3, RES_NECK, 500, LANE_ACTIVITY, POLICY_REJECT, 0)
assert(sceneStart(eng, desc, 0) === 0, 'reject same-lane conflict')

// Step at t=12ms: remaining_ms = 488 for neck, 188 for expr
assert(sceneStep(eng, out, 12) === 88, 'next_delay to event at 100ms')
assert(sceneOutActiveResources(out) === (RES_NECK | RES_EXPRESSION), 'active resources')
assert(sceneOutExclusiveActive(out) === 0, 'not exclusive')
assert(sceneOutCmdCount(out) === 2, 'two initial cmds')
assert(sceneOutCmdTrackId(out, 0) === 0 && sceneOutCmdRemainingMs(out, 0) === 488, 'neck remaining 488')
assert(sceneOutCmdSceneId(out, 1) === reactId && sceneOutCmdRemainingMs(out, 1) === 188, 'expr remaining 188')

// Step at t=125ms: event fires, cosine(0.25) ~ 0.1464
sceneStep(eng, out, 125)
assert(
  sceneOutEventCount(out) === 1 && sceneOutEventKind(out, 0) === 7 && sceneOutEventPayload(out, 0) === 42,
  'event fired',
)
assert(Math.abs(sceneOutSampleValue(out, 0) - 0.1464466) < 1e-4, 'cosine 0.25')
assert(sceneOutSampleSceneId(out, 0) === actId, 'neck still owned by activity')
assert(sceneOutSampleSceneId(out, 2) === reactId, 'expr owned by reaction')

// Multi-turn POS_REL +4*PI + infinite velocity -> POS_ABS anti-unwinding
sceneReset(eng)
sceneDescInit(desc, 1, RES_NECK, 1000, LANE_ACTIVITY, POLICY_REPLACE, 0)
assert(sceneDescAddSegment(desc, 0, 0, 1000, MODE_POS_REL, CURVE_LINEAR, 4 * Math.PI) === 1, 'add +4pi')
sceneStart(eng, desc, 0)
sceneStep(eng, out, 500)
assert(Math.abs(sceneOutSampleValue(out, 0) - 2 * Math.PI) < 1e-3, 'pos_rel 2pi at halfway')

sceneDescInit(desc, 1, RES_NECK, 0, LANE_ACTIVITY, POLICY_REPLACE, 0)
assert(sceneDescAddSegment(desc, 0, 0, 0, MODE_VELOCITY, CURVE_LINEAR, 2 * Math.PI) === 1, 'add vel')
const velId = sceneStart(eng, desc, 1000)
sceneStep(eng, out, 1000)
assert(sceneOutSampleMode(out, 0) === MODE_VELOCITY, 'velocity mode')
sceneStep(eng, out, 3250)
assert(sceneCancel(eng, velId) === 1, 'cancel vel')

sceneDescInit(desc, 1, RES_NECK, 500, LANE_ACTIVITY, POLICY_REPLACE, 0)
assert(sceneDescAddSegment(desc, 0, 0, 500, MODE_POS_ABS, CURVE_LINEAR, 0.0) === 1, 'add abs 0')
sceneStart(eng, desc, 3250)
sceneStep(eng, out, 3250)
assert(Math.abs(sceneOutSampleValue(out, 0)) <= Math.PI + 1e-4, 'anti-unwinding wrapped within [-pi, pi]')
assert(sceneCancelOwner(eng, 1) === 1, 'cancel owner')
assert(sceneStep(eng, out, 3300) === -1, 'idle after cancel')
assert(sceneOutSampleActive(out, 0) === 0, 'track inactive')
assert(sceneOutCmdValue !== undefined, 'cmd value bound')

// LED hue-circle shortest fade (350 -> 10 passes through 0 red)
sceneReset(eng)
sceneDescInit(desc, 1, RES_LIGHT, 600, LANE_ACTIVITY, POLICY_REPLACE, 0)
assert(sceneDescAddLightStep(desc, 0, 0, 0, LIGHT_SOLID, CURVE_STEP, HUE_SHORTEST, 350, 1, 1) === 1, 'add solid')
assert(sceneDescAddLightStep(desc, 100, 400, 0, LIGHT_FADE, CURVE_LINEAR, HUE_SHORTEST, 10, 1, 1) === 1, 'add fade')
const lightId = sceneStart(eng, desc, 0)
assert(sceneStep(eng, out, 0) === 100, 'next_delay to light step')
assert(
  sceneOutLightActive(out) === 1 && sceneOutLightChanged(out) === 1 && sceneOutLightSceneId(out) === lightId,
  'light active',
)
sceneStep(eng, out, 100)
assert(sceneOutLightPattern(out) === LIGHT_FADE && sceneOutLightChanged(out) === 1, 'fade entered')
sceneStep(eng, out, 300)
assert(sceneOutLightChanged(out) === 0, 'fade steady')
assert(Math.abs(sceneOutLightHue(out)) < 1e-2, 'hue passes through 0')
assert(sceneOutLightR(out) === 255 && sceneOutLightG(out) === 0 && sceneOutLightB(out) === 0, 'red at midpoint')

sceneReset(eng)
sceneDescInit(desc, 1, RES_AUDIO, 0, LANE_IDLE, POLICY_REPLACE, 0)
assert(sceneDescAddEvent(desc, 100, 7, 1) === 1, 'add marker for replaced scene')
const replacedId = sceneStart(eng, desc, 0)
const cancelledId = sceneStart(eng, desc, 0)
assert(sceneCancelOwner(eng, 1) === 1, 'cancel only the replacement')
sceneDescInit(desc, 2, RES_AUDIO, 100, LANE_REACTION, POLICY_REPLACE, 0)
assert(sceneDescAddEvent(desc, 100, 7, -1) === 1, 'add final marker')
const completedId = sceneStart(eng, desc, 0)

sceneStep(eng, out, 100)
assert(sceneOutEventCount(out) === 1, 'discard cancelled and replaced markers')
assert(sceneOutEventSceneId(out, 0) === completedId, 'marker has the matching scene id')
assert(sceneOutEventOffset(out, 0) === 100 && sceneOutEventPayload(out, 0) === -1, 'final marker data')
assert(sceneOutEndedCount(out) === 3, 'all three scenes ended')
assert(sceneOutEndedSceneId(out, 0) === replacedId && sceneOutEndedReason(out, 0) === END_REPLACED, 'replaced')
assert(sceneOutEndedSceneId(out, 1) === cancelledId && sceneOutEndedReason(out, 1) === END_CANCELLED, 'cancelled')
assert(sceneOutEndedSceneId(out, 2) === completedId && sceneOutEndedReason(out, 2) === END_COMPLETED, 'completed')
sceneStep(eng, out, 100)
assert(sceneOutEventCount(out) === 0 && sceneOutEndedCount(out) === 0, 'deliver only once')

trace('ok\n')
