const gazeStateSize = native('xs_sc_gaze_state_size')
const gazeStepOutSize = native('xs_sc_gaze_step_out_size')
const gazeInit = native('xs_sc_gaze_init')
const gazeReset = native('xs_sc_gaze_reset')
const gazeSetTarget = native('xs_sc_gaze_set_target')
const gazeClearTarget = native('xs_sc_gaze_clear_target')
const gazeEffectiveTorque = native('xs_sc_gaze_effective_torque')
const gazeSetExplicitTorque = native('xs_sc_gaze_set_explicit_torque')
const gazeCanBeginTemporary = native('xs_sc_gaze_can_begin_temporary')
const gazeBeginTemporary = native('xs_sc_gaze_begin_temporary')
const gazeSupersedeTemporary = native('xs_sc_gaze_supersede_temporary')
const gazeEndTemporary = native('xs_sc_gaze_end_temporary')
const gazeCancelMove = native('xs_sc_gaze_cancel_move')
const gazeStep = native('xs_sc_gaze_step')
const gazeOutFlags = native('xs_sc_gaze_out_flags')
const gazeOutMoveDurationMs = native('xs_sc_gaze_out_move_duration_ms')
const gazeOutMoveYaw = native('xs_sc_gaze_out_move_yaw')
const gazeOutLeftEyeX = native('xs_sc_gaze_out_left_eye_x')
const gazeOutRightEyeX = native('xs_sc_gaze_out_right_eye_x')

const FLAG_UPDATE_EYES = 1
const FLAG_RELEASE_TORQUE = 2
const FLAG_REQUEST_MOVE = 4

function assert(cond, msg) {
  if (!cond) throw new Error(msg)
}

const state = new ArrayBuffer(gazeStateSize())
const out = new ArrayBuffer(gazeStepOutSize())
gazeInit(state)

// Reject non-finite target
assert(gazeSetTarget(state, NaN, 0, 0) === 0, 'reject NaN target')

// Center target updates eyes without requesting neck move
assert(gazeSetTarget(state, 0.8, 0, 0) === 1, 'set center target')
assert(gazeStep(state, out, 0, 1, 0, 0, 0, 500) === 100, 'center sample delay')
assert((gazeOutFlags(out) & FLAG_UPDATE_EYES) !== 0, 'eyes updated')
assert((gazeOutFlags(out) & FLAG_REQUEST_MOVE) === 0, 'no move for center')
assert(gazeOutLeftEyeX(out) > 0.99 && gazeOutRightEyeX(out) > 0.99, 'eyes centered')

// Wide target triggers neck move and schedules torque release at now + ms + 50
assert(gazeSetTarget(state, 0.8, 0.8, 0) === 1, 'set wide target')
assert(gazeStep(state, out, 100, 1, 0, 0, 0, 700) === 100, 'wide sample delay')
assert((gazeOutFlags(out) & FLAG_REQUEST_MOVE) !== 0, 'move requested')
assert(gazeOutMoveDurationMs(out) === 700, 'move duration 700ms')
assert(Math.abs(gazeOutMoveYaw(out) - Math.atan2(1, 1)) < 1e-6, 'move yaw pi/4')
assert(gazeEffectiveTorque(state, 0) === 1, 'torque held during move')
gazeClearTarget(state)
assert(gazeStep(state, out, 200, 0, 0, 0, 0, 500) === 650, 'wait for release')
assert(gazeStep(state, out, 850, 0, 0, 0, 0, 500) === -1, 'idle after release')
assert((gazeOutFlags(out) & FLAG_RELEASE_TORQUE) !== 0, 'torque released')

// Explicit torque prevents torque release
gazeSetExplicitTorque(state, 1)
assert(gazeSetTarget(state, 0.8, -0.8, 0) === 1, 'set second wide target')
gazeStep(state, out, 900, 1, 0, 0, 0, 500)
gazeClearTarget(state)
gazeStep(state, out, 1450, 0, 0, 0, 0, 500)
assert((gazeOutFlags(out) & FLAG_RELEASE_TORQUE) === 0, 'explicit torque blocks release')
gazeSetExplicitTorque(state, 0)

// Temporary motion preemption suppresses gaze move and protects torque
assert(gazeCanBeginTemporary(state) === 1, 'can begin temporary')
gazeBeginTemporary(state)
assert(gazeCanBeginTemporary(state) === 0, 'cannot nest temporary')
assert(gazeEffectiveTorque(state, 0) === 1, 'temporary protects torque')
assert(gazeSetTarget(state, 0.8, 0.8, 0) === 1, 'target during temporary')
gazeStep(state, out, 1500, 1, 0, 0, 0, 500)
assert((gazeOutFlags(out) & FLAG_UPDATE_EYES) !== 0, 'eyes still update during temporary')
assert((gazeOutFlags(out) & FLAG_REQUEST_MOVE) === 0, 'temporary suppresses move')
gazeSupersedeTemporary(state)
gazeEndTemporary(state)
assert(gazeEffectiveTorque(state, 0) === 0, 'torque released after temporary')

// Cancel move and reset
gazeStep(state, out, 1600, 1, 0, 0, 0, 500)
assert((gazeOutFlags(out) & FLAG_REQUEST_MOVE) !== 0, 'move resumes after temporary')
assert(gazeCancelMove(state) === 1, 'cancel move requests torque release')
gazeReset(state)
assert(gazeStep(state, out, 1700, 0, 0, 0, 0, 500) === -1, 'idle after reset')

trace('ok\n')
