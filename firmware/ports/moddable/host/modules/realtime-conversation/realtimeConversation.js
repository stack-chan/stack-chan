// Copyright (c) 2026 Shinya Ishikawa
// SPDX-License-Identifier: Apache-2.0

import { borrowLiveAudio, liveAudioRequirements, preparedAudioRequirements } from 'realtimeConversation/audioLease'
import Protocol from 'realtimeConversation/core'
import fetch from 'realtimeConversation/http'
import { liveConversation } from 'realtimeConversation/session'
import Transport from 'realtimeConversation/transport'
import { createVoiceScope } from 'stackchan/voice/scope'
import Timer from 'timer'

function createLiveConversation(options, prepared) {
  return liveConversation(options, {
    audio: prepared?.requirements ?? liveAudioRequirements,
    createVoiceScope,
    borrowLiveAudio,
    setTimer: (fn, ms) => Timer.set(fn, ms),
    clearTimer: (timer) => Timer.clear(timer),
    createProtocol: (settings, lease) => {
      if (prepared && lease.preparedTransport !== prepared.transport)
        throw new Error('Expected the prepared WebRTC audio lease')
      return new Protocol(settings, {
        prepared,
        createTransport(callback) {
          if (!prepared) return new Transport(callback, lease)
          prepared.handoff(callback)
          return prepared.transport
        },
        fetch,
        setTimeout: (fn, ms) => Timer.set(fn, ms),
        clearTimeout: (timer) => Timer.clear(timer),
      })
    },
  })
}

async function prepareLiveConversation({ signal } = {}) {
  if (signal?.aborted) throw signal.reason ?? new Error('Cancelled')
  let transport,
    timer,
    rejectOffer,
    consumed = false,
    handedOff = false,
    claimed = false,
    stopped = false,
    closing
  const cancel = () => {
    if (handedOff) return Promise.resolve()
    if (stopped) return closing
    stopped = true
    if (timer !== undefined) Timer.clear(timer)
    signal?.removeEventListener('abort', abort)
    rejectOffer?.(signal?.reason ?? new Error('Preparation cancelled'))
    closing = Promise.resolve(transport?.close())
    return closing
  }
  const abort = () => {
    void cancel()
  }
  try {
    const sdp = await new Promise((resolve, reject) => {
      rejectOffer = reject
      transport = new Transport((event) => {
        if (event.type === 'offer') {
          if (typeof event.sdp !== 'string' || !event.sdp.startsWith('v=0') || event.sdp.length > 65536) {
            reject(new Error('Invalid prepared WebRTC offer'))
            return
          }
          resolve(event.sdp)
        } else if (event.type === 'error' || event.type === 'disconnected') {
          reject(new Error('Prepared WebRTC transport failed'))
          void cancel()
        }
      })
      signal?.addEventListener('abort', abort)
      timer = Timer.set(() => {
        if (!claimed) abort()
      }, 60000)
      transport.start({ deferredMedia: true })
    })
    if (stopped) throw signal?.reason ?? new Error('Preparation cancelled')
    rejectOffer = undefined
    return {
      sdp,
      cancel,
      get available() {
        return !stopped && !consumed
      },
      claim() {
        if (stopped || consumed) return false
        if (!claimed) {
          claimed = true
          Timer.clear(timer)
          timer = Timer.set(abort, 60000)
        }
        return true
      },
      create(options, activation) {
        if (stopped || consumed) throw new Error('Prepared WebRTC transport unavailable')
        consumed = true
        // A pipeline can reject the media budget before opening the protocol.
        // Keep the abort listener and expiry until the peer has a new owner.
        try {
          return createLiveConversation(options, {
            transport,
            handoff(callback) {
              if (stopped) throw new Error('Prepared WebRTC transport unavailable')
              transport.setReceiver(callback)
              handedOff = true
              if (timer !== undefined) Timer.clear(timer)
              timer = undefined
              signal?.removeEventListener('abort', abort)
            },
            activation,
            requirements: preparedAudioRequirements(transport),
          })
        } catch (error) {
          void cancel()
          throw error
        }
      },
    }
  } catch (error) {
    await cancel()
    throw error
  }
}

export const LiveConversation = {
  create: (options) => createLiveConversation(options),
  prepare: prepareLiveConversation,
}
