import { neckTargetRad } from 'neck-trajectory'
import { PWMServoDriver } from 'sg90-driver'

const driver = new PWMServoDriver({
  pwmPan: 16,
  pwmTilt: 17,
})

const samples = [
  [0, 0],
  [37000, 13135411],
  [100000, 80000000],
  [200000, 160000000],
  [271000, 115195134],
  [400000, 0],
  [560000, 0],
]
for (const [us, expected] of samples) {
  const returning = us >= 200000
  const angle = neckTargetRad(returning ? 0.16 : 0, returning ? 0 : 0.16, us - (returning ? 200000 : 0), 200000)
  const nrad = Math.round(angle * 1e9)
  if (Math.abs(nrad - expected) > 1) throw new Error(`pitch ${nrad} nrad at ${us} us`)
  trace(`${us} us = ${nrad} nrad\n`)
}
driver.applyRotation({ y: 0.05, p: 0.16, r: 0 }, 0)

import Timer from 'timer'

Timer.set(() => {
  driver.getRotation((result) => {
    if (!result.success || result.value.y !== 0.05 || result.value.p !== 0.16) throw new Error('SG90 target')
    trace('ok\n')
  })
}, 100)
