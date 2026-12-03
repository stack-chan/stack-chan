const sceneEngineSize = native('xs_sc_scene_engine_size')
const sceneDescSize = native('xs_sc_scene_desc_size')
const sceneStepOutSize = native('xs_sc_scene_step_out_size')
const sceneInit = native('xs_sc_scene_init')
const sceneReset = native('xs_sc_scene_reset')
const sceneDescInit = native('xs_sc_scene_desc_init')
const sceneDescAddSegment = native('xs_sc_scene_desc_add_segment')
const sceneDescAddEvent = native('xs_sc_scene_desc_add_event')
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
const sceneOutEventKind = native('xs_sc_scene_out_event_kind')
const sceneOutEventPayload = native('xs_sc_scene_out_event_payload')

const RES_NECK = 1 << 0
const RES_EXPRESSION = 1 << 1
const LANE_IDLE = 0
const LANE_ACTIVITY = 1
const LANE_REACTION = 2
const POLICY_REPLACE = 0
const POLICY_REJECT = 1
const MODE_POS_ABS = 0
const MODE_POS_REL = 1
const MODE_VELOCITY = 2
const CURVE_LINEAR = 1
const CURVE_COSINE_IN_OUT = 3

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
assert(sceneOutEventCount(out) === 1 && sceneOutEventKind(out, 0) === 7 && sceneOutEventPayload(out, 0) === 42, 'event fired')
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

trace('ok\n')
