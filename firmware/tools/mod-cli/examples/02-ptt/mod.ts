import { defineMod } from 'mod-kit'
import { isErr } from 'stackchan-result'

const RECORDING_MS = 2000

export const { onContextCreated, onClose } = defineMod({
  async setup(context, _options, scope) {
    const button = context.input.button?.a
    if (!button || !context.audio.microphone) {
      trace('[api-study] 02-ptt unsupported\n')
      context.ui.showBalloon('A button and microphone are required.')
      scope.own(() => context.ui.hideBalloon())
      return
    }

    let closed = false
    let state: 'idle' | 'recording' | 'playing' = 'idle'
    let cancelRecording = false
    let pending: Promise<void> | undefined

    const onButton = (event: { pressed: boolean }) => {
      if (!event.pressed || closed) return

      if (state === 'recording') {
        cancelRecording = true
        context.ui.showBalloon('Recording will be discarded.')
        return
      }
      if (state === 'playing') {
        context.ui.showBalloon('Playback cannot be stopped by this API.')
        return
      }

      state = 'recording'
      cancelRecording = false
      pending = recordAndPlay().finally(() => { pending = undefined })
    }

    const recordAndPlay = async () => {
      context.ui.showBalloon(`Recording for ${RECORDING_MS / 1000}s. Press A again to discard.`)
      try {
        const captured = await context.audio.record(RECORDING_MS)
        if (closed) return
        if (isErr(captured)) {
          context.ui.showBalloon(`Record failed: ${captured.error.code}`)
          return
        }
        if (closed || cancelRecording) return

        state = 'playing'
        context.ui.showBalloon('Playing recording.')
        const played = await context.audio.playAudio(captured.value)
        if (closed) return
        if (isErr(played)) {
          context.ui.showBalloon(`Playback failed: ${played.error.code}`)
          return
        }
        if (!closed) context.ui.showBalloon('Press A to record again.')
      } catch (error) {
        if (!closed) trace(`[ptt] unexpected error: ${String(error)}\n`)
      } finally {
        state = 'idle'
        cancelRecording = false
      }
    }

    const previousHandler = button.onEvent
    button.onEvent = onButton

    scope.own(async () => {
      closed = true
      // Do not overwrite a handler installed by another owner after this MOD.
      if (button.onEvent === onButton) button.onEvent = previousHandler
      await pending
      context.ui.hideBalloon()
    })

    context.ui.showBalloon('Press A to record for 2s and play it locally.')
    trace('[api-study] 02-ptt ready\n')
  },
})
