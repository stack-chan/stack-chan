import { defineMod } from 'mod-kit'

const RECORDING_MS = 2000

export default defineMod({
  async setup(context) {
    const button = context.input.button?.a
    if (!button || !context.audio.microphone) {
      context.log.info('[api-study] 02-ptt unsupported')
      context.ui.showBalloon('A button and microphone are required.')
      return
    }

    let state: 'idle' | 'recording' | 'playing' = 'idle'
    let cancelRecording = false
    let pending: Promise<void> | undefined

    const onButton = (event: { pressed: boolean }) => {
      if (!event.pressed || context.lifecycle.closed) return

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
        if (context.lifecycle.closed) return
        if (!captured.ok) {
          context.ui.showBalloon(`Record failed: ${captured.error.code}`)
          return
        }
        if (context.lifecycle.closed || cancelRecording) return

        state = 'playing'
        context.ui.showBalloon('Playing recording.')
        const played = await context.audio.playAudio(captured.value)
        if (context.lifecycle.closed) return
        if (!played.ok) {
          context.ui.showBalloon(`Playback failed: ${played.error.code}`)
          return
        }
        if (!context.lifecycle.closed) context.ui.showBalloon('Press A to record again.')
      } catch (error) {
        if (!context.lifecycle.closed) context.log.error(`[ptt] unexpected error: ${String(error)}`)
      } finally {
        state = 'idle'
        cancelRecording = false
      }
    }

    context.lifecycle.onClose(() => pending)

    button.subscribe(onButton)

    context.ui.showBalloon('Press A to record for 2s and play it locally.')
    context.log.info('[api-study] 02-ptt ready')
  },
})
