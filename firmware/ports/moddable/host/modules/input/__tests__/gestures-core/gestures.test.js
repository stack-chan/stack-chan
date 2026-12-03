const panelStateSize = native('xs_sc_panel_state_size')
const panelEventSize = native('xs_sc_panel_event_size')
const panelInit = native('xs_sc_panel_init')
const panelReset = native('xs_sc_panel_reset')
const panelUpdate = native('xs_sc_panel_update')

const imuStateSize = native('xs_sc_imu_state_size')
const imuInit = native('xs_sc_imu_init')
const imuReset = native('xs_sc_imu_reset')
const imuUpdate = native('xs_sc_imu_update')

function assert(cond, msg) {
  if (!cond) throw new Error(msg)
}

// Panel recognizer test
const panelState = new ArrayBuffer(panelStateSize())
const panelEvent = new ArrayBuffer(panelEventSize())
const evView = new Int32Array(panelEvent)
panelInit(panelState)

assert(panelUpdate(panelState, panelEvent, 0, 1, 0, 100) === 1, 'panel press')
assert(panelUpdate(panelState, panelEvent, 0, 6, 1, 250) === 0, 'panel wobble')
assert(panelUpdate(panelState, panelEvent, 0, 0, 0, 400) === 2, 'panel release')
assert(evView[3] === 1 && evView[4] === 300 && evView[5] === 14 && evView[6] === 0, 'panel tap fields')

assert(panelUpdate(panelState, panelEvent, 3, 0, 0, 500) === 1, 'panel swipe press')
assert(panelUpdate(panelState, panelEvent, 0, 0, 3, 550) === 3, 'panel forward swipe')
panelReset(panelState)
assert(panelUpdate(panelState, panelEvent, 0, 0, 0, 600) === 0, 'panel reset to idle')

// IMU recognizer test: gyro shake OFF by default
const imuState = new ArrayBuffer(imuStateSize())
imuInit(imuState)
for (let i = 0; i < 15; i += 1) {
  assert(imuUpdate(imuState, 0, 0, 0, 0, 1, 5, 0, 0, i * 100) === 0, 'gyro shake off by default')
}

// IMU recognizer test: gyro shake ON when configured
imuInit(imuState, 1.2, 3.0, 1, 5, 1500, 0.75, 3)
for (let i = 0; i < 4; i += 1) {
  assert(imuUpdate(imuState, 0, 0, 0, 0, 1, 3.5, 0, 0, i * 100) === 0, 'gyro shake warmup')
}
assert(imuUpdate(imuState, 0, 0, 0, 0, 1, 3.5, 0, 0, 400) === 1, 'gyro shake fires')

// IMU reset clears refractory and posture state
imuReset(imuState)
assert(imuUpdate(imuState, 1, 9.8, 0, 0, 0, 0, 0, 0, 500) === 0, 'posture 1')
assert(imuUpdate(imuState, 1, 9.8, 0, 0, 0, 0, 0, 0, 600) === 0, 'posture 2')
assert(imuUpdate(imuState, 1, 9.8, 0, 0, 0, 0, 0, 0, 700) === 4, 'posture fallenLeft')

trace('ok\n')
