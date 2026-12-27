import { neckTargetRad } from 'neck-trajectory'
import { PWMServoDriver } from 'sg90-driver'
import Timer from 'timer'

if (Math.abs(neckTargetRad(0, 0.16, 37000, 200000) - 0.013135411) > 1e-9) throw new Error('neck interpolation')

const driver = new PWMServoDriver({ pwmPan: 16, pwmTilt: 17 })
driver.applyRotation({ y: -0.1, p: 0, r: 0 }, 1)
driver.applyRotation({ y: 0.05, p: 0.16, r: 0 }, 0.02)
Timer.set(() => {
  driver.getRotation((result) => {
    if (!result.success || result.value.y !== 0.05 || result.value.p !== 0.16) throw new Error('SG90 target')
    trace('@@STACKCHAN_TEST:PASS@@\n')
  })
}, 150)
