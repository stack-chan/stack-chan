// Copyright (c) 2026 Shinya Ishikawa
// SPDX-License-Identifier: Apache-2.0

#include <assert.h>
#include "../esp32/gemini-peer.h"

int main(void)
{
	GeminiChannels channels = {0};
	assert(geminiSendStream(&channels) == -1);
	geminiOpened(&channels, NULL, 1);
	geminiOpened(&channels, "oai-events", 5);
	assert(!geminiReceive(&channels, 5));
	assert(!geminiClosed(&channels, 5));
	geminiOpened(&channels, "events", 0);
	geminiOpened(&channels, "events", 0);
	assert(geminiSendStream(&channels) == 0);
	geminiOpened(&channels, "events", 1);
	geminiOpened(&channels, "events", 4);
	assert(!geminiReceive(&channels, 4));
	assert(geminiReceive(&channels, 1));
	assert(geminiSendStream(&channels) == 1);
	assert(!geminiReceive(&channels, 0));
	assert(!geminiClosed(&channels, 0));
	assert(geminiReceive(&channels, 1));
	assert(geminiClosed(&channels, 1));
	assert(!geminiReceive(&channels, 1));
	assert(geminiSendStream(&channels) == -1);

	GeminiChannels early = {0};
	geminiOpened(&early, "events", 1);
	geminiOpened(&early, "events", 0);
	assert(!geminiClosed(&early, 1));
	assert(geminiSendStream(&early) == 0);
	assert(geminiReceive(&early, 0));
	assert(geminiClosed(&early, 0));

	unsigned idle = 0;
	for (int i = 0; i < 60; i++) idle = playbackIdleMs(idle, false, false, false);
	assert(idle == 0);
	assert(playbackIdleMs(idle, false, true, false) == 10);
	for (int i = 0; i < 50; i++) idle = playbackIdleMs(idle, false, false, true);
	assert(idle == 500);
	assert(playbackIdleMs(idle, true, true, true) == 0);
	assert(playbackIdleMs(10000, false, false, true) == 10000);
	return 0;
}
