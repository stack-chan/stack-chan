import { render, screen } from '@testing-library/react'
import { describe, expect, it, vi } from 'vitest'

import { I18nProvider } from '@/app/i18n-provider'

import { useSimulatorEngine } from './use-simulator-engine'

const engine = vi.hoisted(() => ({ construct: vi.fn(), start: vi.fn(async () => {}), dispose: vi.fn() }))

vi.mock('@/services/simulator/simulator-engine.mjs', () => ({
  SimulatorEngine: class {
    constructor() {
      engine.construct()
    }
    start = engine.start
    dispose = engine.dispose
  },
}))

describe('useSimulatorEngine', () => {
  it('reports WebGL construction failure and allows the next archive to bootstrap a fresh engine', async () => {
    const error = new Error('Error creating WebGL context.')
    engine.construct.mockImplementationOnce(() => {
      throw error
    })
    const onError = vi.fn()
    function Harness({ initialMod }: { initialMod?: { name: string; bytes: Uint8Array } }) {
      const simulator = useSimulatorEngine({ initialMod, persistence: 'session', onError })
      return (
        <>
          <canvas ref={simulator.viewportRef} />
          <canvas ref={simulator.screenRef} />
          {simulator.operation.status === 'error' && <p role="alert">{simulator.operation.error.message}</p>}
        </>
      )
    }
    function view(initialMod?: Parameters<typeof Harness>[0]['initialMod']) {
      return (
        <I18nProvider>
          <Harness initialMod={initialMod} />
        </I18nProvider>
      )
    }

    const { rerender } = render(view())
    expect(screen.getByRole('alert')).toHaveTextContent(error.message)
    expect(onError).toHaveBeenCalledWith(error)

    rerender(view({ name: 'scene.xsa', bytes: new Uint8Array([0, 0, 0, 8, 0x58, 0x53, 0x5f, 0x41]) }))
    await vi.waitFor(() => expect(engine.start).toHaveBeenCalledOnce())
  })
})
