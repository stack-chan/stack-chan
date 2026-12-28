// Copyright (c) 2026 Shinya Ishikawa
// SPDX-License-Identifier: Apache-2.0

#ifndef STACKCHAN_GEMINI_PEER_H
#define STACKCHAN_GEMINI_PEER_H

#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

/* ESP peer serializes channel callbacks. Only the sender reads the route
 * from a different task. Zero means no route, since SCTP stream 0 is valid. */
typedef struct {
	uint16_t ids[2];
	unsigned count;
	bool pinned;
	atomic_uint route;
} GeminiChannels;

static inline int geminiSendStream(const GeminiChannels *channels)
{
	return (int)atomic_load(&channels->route) - 1;
}

static inline void geminiOpened(GeminiChannels *channels, const char *label, uint16_t id)
{
	if (!label || strcmp(label, "events") || channels->count == 2 || channels->pinned) return;
	if (channels->count && channels->ids[0] == id) return;
	channels->ids[channels->count++] = id;
	if (channels->count == 1) atomic_store(&channels->route, id + 1u);
}

static inline bool geminiReceive(GeminiChannels *channels, uint16_t id)
{
	if (channels->pinned) return geminiSendStream(channels) == id;
	for (unsigned i = 0; i < channels->count; ++i) {
		if (channels->ids[i] != id) continue;
		/* Both peers can open "events". Reply on the one carrying events. */
		channels->pinned = true;
		atomic_store(&channels->route, id + 1u);
		return true;
	}
	return false;
}

static inline bool geminiClosed(GeminiChannels *channels, uint16_t id)
{
	for (unsigned i = 0; i < channels->count; ++i) {
		if (channels->ids[i] != id) continue;
		channels->ids[i] = channels->ids[--channels->count];
		if (geminiSendStream(channels) != id) return false;
		if (channels->count && !channels->pinned) {
			atomic_store(&channels->route, channels->ids[0] + 1u);
			return false;
		}
		atomic_store(&channels->route, 0);
		return true;
	}
	return false;
}

/* Do not count packet loss as silence. A turn-end event permits DTX
 * only while the playout queue is empty. Late speech resets the gate. */
static inline unsigned playbackIdleMs(unsigned idle, bool audible, bool completePcm, bool endedAndDrained)
{
	if (audible) return 0;
	return (completePcm || endedAndDrained) && idle < 10000 ? idle + 10 : idle;
}

#endif
