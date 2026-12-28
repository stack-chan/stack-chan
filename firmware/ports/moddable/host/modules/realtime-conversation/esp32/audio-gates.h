// Copyright (c) 2026 Shinya Ishikawa
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdbool.h>

// Both controls run on the owning XS machine. The media task sees only
// the resulting atomic mute state. A prepared lease starts with input off.
typedef struct {
	bool inputEnabled;
	bool sessionMuted;
} LiveInputGate;

// Ordinary leases have audio at start. A deferred peer only has a
// placeholder until the pipeline adopts it.
static inline bool liveLeaseReady(bool deferred, bool adopted)
{
	return !deferred || adopted;
}

static inline bool liveInputMuted(const LiveInputGate *gate)
{
	return !gate->inputEnabled || gate->sessionMuted;
}

// The decoder must retain the first new frame until the audio task has
// drained the previous turn. Only the audio task reads the stream buffer.
typedef enum { LIVE_DROP, LIVE_WAIT, LIVE_WRITE } LiveRenderAction;

static inline LiveRenderAction liveRenderAction(bool stopped, bool flushing, bool discardPending)
{
	if (stopped || flushing) return LIVE_DROP;
	return discardPending ? LIVE_WAIT : LIVE_WRITE;
}
