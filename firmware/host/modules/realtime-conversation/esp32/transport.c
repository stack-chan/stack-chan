// Copyright (c) 2026 Shinya Ishikawa
// SPDX-License-Identifier: Apache-2.0

#include "xsmc.h"
#include "xsHost.h"
#include "mc.defines.h"
#if MODDEF_PHONECALL_YAW_MAILBOX
#include "phone-yaw-mailbox.h"
#endif
#include "esp_webrtc.h"
#include "esp_capture_sink.h"
#include "esp_webrtc_defaults.h"
#include "esp_peer_default.h"
#include "esp_audio_enc_default.h"
#include "esp_audio_dec_default.h"
#include "media_lib_adapter.h"
#include "media_lib_os.h"
#include "esp_heap_caps.h"
#include "liveAudio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#define EVENT_BYTES 131072
#define EVENT_COUNT 128
#define COMMAND_COUNT 8

#if MODDEF_PHONECALL_YAW_MAILBOX
enum { kCameraFrameBytes = 96 * 96 * 2, kCameraChunkBytes = 768, kCameraHeaderBytes = 12, kCameraChunkMs = 40 };
typedef struct {
	unsigned generation;
	uint8_t data[kCameraFrameBytes];
} CameraPreviewFrame;
#endif

enum { kOffer = 1, kMessage, kError, kDisconnected, kAnswer, kSend, kControlLost };
typedef struct { int type, size, code; char *data; } LiveMessage;
typedef struct {
	LiveAudio *audio;
	esp_webrtc_media_provider_t provider;
	atomic_uint owners;
} AudioLease;
typedef struct {
	AudioLease *lease;
	QueueHandle_t events, commands;
	atomic_bool stopping, done, muted;
	atomic_int failure;
	atomic_uint queuedBytes, volume, lastPollTick;
	bool started, errorRead, captureOnly, audioWithoutControl;
	atomic_bool controlLost;
	atomic_uint encodedFrames, encodedPts;
	atomic_uint peerEvents, lastPeerEvent, dataMessages;
	const char *failureStage;
	esp_webrtc_handle_t rtc;
	esp_peer_signaling_cfg_t signal;
	LiveAudioStats stats;
	portMUX_TYPE lock;
#if MODDEF_PHONECALL_YAW_MAILBOX
	_Atomic(CameraPreviewFrame *) cameraFrame;
	atomic_bool cameraOnline;
	atomic_uint cameraGeneration;
	atomic_uint cameraOffers, cameraOffline, cameraBusy, cameraChunks, cameraFrames, cameraSendErrors;
	atomic_int cameraSendError;
	uint32_t cameraId, cameraOffset;
	TickType_t cameraLastSend;
#endif
} LiveTransport;

/* I2S and media-library schedulers are process-wide resources. Multiple XS
 * Workers can construct transports concurrently; retain this lease until every
 * native task has stopped, including constructor and startup failure paths. */
static _Atomic(LiveTransport *) gOwner;
static bool gAdapters;
static _Atomic(AudioLease *) audioOwner;
extern int stackchanRealtimeMediaInit(void);
extern int stackchanRealtimeCodecInit(void);

static void fail(LiveTransport *t, int code)
{
	int expected = 0;
	atomic_compare_exchange_strong(&t->failure, &expected, code ? code : -1);
}
static int enqueue(LiveTransport *t, int type, const void *data, int size)
{
	if (atomic_load(&t->stopping)) return 0;
	if (size < 0 || size > EVENT_BYTES) { fail(t, ESP_ERR_INVALID_SIZE); return -1; }
	unsigned previous = atomic_fetch_add(&t->queuedBytes, size);
	if (previous + size > EVENT_BYTES) {
		atomic_fetch_sub(&t->queuedBytes, size); fail(t, ESP_ERR_NO_MEM); return -1;
	}
	LiveMessage msg = {.type = type, .size = size};
	if (size) {
		msg.data = malloc(size + 1);
		if (!msg.data) { atomic_fetch_sub(&t->queuedBytes, size); fail(t, ESP_ERR_NO_MEM); return -1; }
		memcpy(msg.data, data, size);
		msg.data[size] = 0;
	}
	if (xQueueSend(t->events, &msg, 0) != pdPASS) {
		free(msg.data); atomic_fetch_sub(&t->queuedBytes, size); fail(t, ESP_ERR_NO_MEM); return -1;
	}
	return 0;
}
static int signalStart(esp_peer_signaling_cfg_t *cfg, esp_peer_signaling_handle_t *handle)
{
	LiveTransport *t = *(LiveTransport **)cfg->extra_cfg;
	t->signal = *cfg;
	*handle = t;
	esp_peer_signaling_ice_info_t ice = {.is_initiator = true};
	int err = cfg->on_ice_info(&ice, cfg->ctx);
	return err ? err : cfg->on_connected(cfg->ctx);
}
static int signalSend(esp_peer_signaling_handle_t handle, esp_peer_signaling_msg_t *msg)
{
	if (msg->type == ESP_PEER_SIGNALING_MSG_SDP)
		return enqueue(handle, kOffer, msg->data, msg->size);
	return 0;
}
static int signalStop(esp_peer_signaling_handle_t handle) { return 0; }
static const esp_peer_signaling_impl_t signaling = {.start = signalStart, .send_msg = signalSend, .stop = signalStop};
static int onData(esp_webrtc_custom_data_via_t via, uint8_t *data, int size, void *ctx)
{
	if (via == ESP_WEBRTC_CUSTOM_DATA_VIA_DATA_CHANNEL)
		atomic_fetch_add(&((LiveTransport *)ctx)->dataMessages, 1);
#if MODDEF_PHONECALL_YAW_MAILBOX
	LiveTransport *transport = ctx;
	if (via == ESP_WEBRTC_CUSTOM_DATA_VIA_DATA_CHANNEL && !atomic_load(&transport->stopping)) {
		char ack[176] = {0};
		if (receivePhoneYaw(transport, data, size, ack, sizeof(ack))) {
			if (ack[0]) {
				LiveMessage message = {.type = kSend, .size = strlen(ack), .data = strdup(ack)};
				if (message.data && xQueueSend(transport->commands, &message, 0) != pdPASS) free(message.data);
			}
			return 0;
		}
	}
#endif
	return via == ESP_WEBRTC_CUSTOM_DATA_VIA_DATA_CHANNEL ? enqueue(ctx, kMessage, data, size) : 0;
}
static void reportControlLost(LiveTransport *t)
{
#if MODDEF_PHONECALL_YAW_MAILBOX
	atomic_store(&t->cameraOnline, false);
	closePhoneYaw(t);
#endif
	if (!atomic_exchange(&t->controlLost, true)) enqueue(t, kControlLost, NULL, 0);
}
static int onEvent(esp_webrtc_event_t *event, void *ctx)
{
	LiveTransport *t = ctx;
	if (atomic_load(&t->stopping)) return 0;
	atomic_store(&t->lastPeerEvent, event->type);
	if (event->type < 32) atomic_fetch_or(&t->peerEvents, 1U << event->type);
#if MODDEF_PHONECALL_YAW_MAILBOX
	if (event->type == ESP_WEBRTC_EVENT_DATA_CHANNEL_OPENED && t->audioWithoutControl)
		atomic_store(&t->cameraOnline, true);
	else if (event->type == ESP_WEBRTC_EVENT_DATA_CHANNEL_CLOSED ||
		event->type == ESP_WEBRTC_EVENT_DATA_CHANNEL_DISCONNECTED || event->type == ESP_WEBRTC_EVENT_DISCONNECTED)
		atomic_store(&t->cameraOnline, false);
#endif
	if (event->type == ESP_WEBRTC_EVENT_DATA_CHANNEL_CONNECTED) {
		esp_peer_data_channel_cfg_t cfg = {.type = ESP_PEER_DATA_CHANNEL_RELIABLE, .ordered = true, .label = "oai-events"};
		esp_peer_handle_t peer = NULL;
		int err = esp_webrtc_get_peer_connection(t->rtc, &peer);
		if (!err) err = esp_peer_create_data_channel(peer, &cfg);
		if (err && t->audioWithoutControl) reportControlLost(t);
		else if (err) fail(t, err);
	}
	else if (event->type == ESP_WEBRTC_EVENT_CONNECT_FAILED) fail(t, ESP_FAIL);
	else if (t->audioWithoutControl && (event->type == ESP_WEBRTC_EVENT_DATA_CHANNEL_CLOSED ||
		event->type == ESP_WEBRTC_EVENT_DATA_CHANNEL_DISCONNECTED)) reportControlLost(t);
	else if (event->type == ESP_WEBRTC_EVENT_DISCONNECTED || event->type == ESP_WEBRTC_EVENT_DATA_CHANNEL_CLOSED ||
		event->type == ESP_WEBRTC_EVENT_DATA_CHANNEL_DISCONNECTED)
		enqueue(t, kDisconnected, NULL, 0);
	return 0;
}
#if MODDEF_PHONECALL_YAW_MAILBOX
static void discardCameraFrame(LiveTransport *t)
{
	free(atomic_exchange(&t->cameraFrame, NULL));
	t->cameraOffset = 0;
}

static void writeCameraWord(uint8_t *dest, uint32_t value)
{
	dest[0] = value >> 24;
	dest[1] = value >> 16;
	dest[2] = value >> 8;
	dest[3] = value;
}

static void sendCameraChunk(LiveTransport *t)
{
	CameraPreviewFrame *frame = atomic_load(&t->cameraFrame);
	if (!frame) return;
	if (!atomic_load(&t->cameraOnline) || frame->generation != atomic_load(&t->cameraGeneration)) {
		discardCameraFrame(t);
		return;
	}
	TickType_t now = xTaskGetTickCount();
	if ((TickType_t)(now - t->cameraLastSend) < pdMS_TO_TICKS(kCameraChunkMs) ||
		uxQueueMessagesWaiting(t->commands)) return;
	t->cameraLastSend = now;
	if (!t->cameraOffset) t->cameraId++;
	uint32_t remaining = kCameraFrameBytes - t->cameraOffset;
	uint32_t size = remaining < kCameraChunkBytes ? remaining : kCameraChunkBytes;
	uint8_t packet[kCameraHeaderBytes + kCameraChunkBytes];
	writeCameraWord(packet, t->cameraId);
	writeCameraWord(packet + 4, t->cameraOffset);
	writeCameraWord(packet + 8, kCameraFrameBytes);
	memcpy(packet + kCameraHeaderBytes, frame->data + t->cameraOffset, size);
	esp_peer_handle_t peer = NULL;
	esp_peer_data_frame_t message = {.type = ESP_PEER_DATA_CHANNEL_DATA,
		.stream_id = 0, .data = packet, .size = kCameraHeaderBytes + size};
	int err = esp_webrtc_get_peer_connection(t->rtc, &peer);
	if (!err) err = esp_peer_send_data(peer, &message);
	if (err) {
		atomic_fetch_add(&t->cameraSendErrors, 1);
		atomic_store(&t->cameraSendError, err);
		discardCameraFrame(t);
		return;
	}
	atomic_fetch_add(&t->cameraChunks, 1);
	t->cameraOffset += size;
	if (t->cameraOffset == kCameraFrameBytes) {
		atomic_fetch_add(&t->cameraFrames, 1);
		discardCameraFrame(t);
	}
}
#endif

static void scheduler(const char *name, media_lib_thread_cfg_t *cfg)
{
	/* Opus encoding and RTP sends can delay inbound RTP long enough to starve playback. */
	if (!strcmp(name, "pc_task")) { cfg->stack_size = 25 * 1024; cfg->priority = 20; cfg->core_id = 1; }
	else if (!strcmp(name, "Adec")) { cfg->stack_size = 40 * 1024; cfg->priority = 19; cfg->core_id = 0; }
	else if (!strcmp(name, "pc_send")) {
		cfg->priority = 19;
		cfg->core_id = 1;
	}
	else if (!strcmp(name, "ARender")) cfg->priority = 20;
	else if (!strcmp(name, "start")) cfg->stack_size = 6 * 1024;
}
static void captureScheduler(const char *name, esp_capture_thread_schedule_cfg_t *cfg)
{
	cfg->stack_in_ext = true;
	/* esp_capture defaults AUD_SRC to priority 5, which competes with XS/TLS
	 * while the decoder is active. Match Espressif's capture sample priority. */
	if (!strcmp(name, "AUD_SRC")) { cfg->priority = 15; cfg->core_id = 0; }
	if (!strcmp(name, "aenc_0")) {
		/* Opus/SILK exceeds esp_capture's 4 KB default on ESP32-P4.
		 * Match the Opus scheduler in esp_capture's audio example. */
		cfg->stack_size = 40 * 1024;
		cfg->priority = 19;
		/* Keep Opus's hot stack in SRAM instead of competing with the
		 * decoder/UI for the S3's external-memory cache. */
		cfg->stack_size = 28 * 1024;
		cfg->stack_in_ext = false;
		cfg->core_id = 1;
	}
}
/* Optional offline probe recorder; never called by a provider session. */
__attribute__((weak)) void liveCaptureProbePacket(const uint8_t *data, size_t size, uint32_t pts) {}
static void worker(void *ctx)
{
	LiveTransport *t = ctx;
	LiveAudio *audio = NULL;
	esp_webrtc_media_provider_t provider = {0};
	esp_capture_sink_handle_t probeSink = NULL;
	int err = 0;
	if (t->lease) { audio = t->lease->audio; provider = t->lease->provider; }
	else err = liveAudioOpen(&audio, &provider, false);
	if (err) { t->failureStage = liveAudioStage(audio); goto done; }
	if (t->captureOnly) {
		/* Match the RTP drain priority when comparing capture throughput. */
		vTaskPrioritySet(NULL, 15);
		esp_capture_sink_cfg_t sink = {.audio_info = {.format_id = ESP_CAPTURE_FMT_ID_OPUS,
			.sample_rate = 16000, .channel = 1, .bits_per_sample = 16}};
		t->failureStage = "capture_probe_setup";
		if ((err = esp_capture_sink_setup(provider.capture, 0, &sink, &probeSink))) goto done;
		if ((err = esp_capture_sink_enable(probeSink, ESP_CAPTURE_RUN_MODE_ALWAYS))) goto done;
		if ((err = esp_capture_start(provider.capture))) goto done;
		goto running;
	}
	esp_peer_default_cfg_t peer = {.agent_recv_timeout = 500, .ice_use_lite_mode = false,
		.rtp_cfg = {.audio_recv_jitter = {.cache_size = 32768}, .send_pool_size = 32768, .send_queue_num = 64}};
	esp_webrtc_cfg_t cfg = {
		.peer_cfg = {.audio_info = {.codec = ESP_PEER_AUDIO_CODEC_OPUS, .sample_rate = 16000, .channel = 1},
			.audio_dir = ESP_PEER_MEDIA_DIR_SEND_RECV, .video_dir = ESP_PEER_MEDIA_DIR_NONE,
			.enable_data_channel = true, .manual_ch_create = true, .no_auto_reconnect = true,
			.on_custom_data = onData, .ctx = t, .extra_cfg = &peer, .extra_size = sizeof(peer)},
		.signaling_cfg = {.extra_cfg = &t, .extra_size = sizeof(t)},
		.peer_impl = esp_peer_get_default_impl(), .signaling_impl = &signaling
	};
	if ((err = esp_webrtc_open(&cfg, &t->rtc))) goto done;
	if ((err = esp_webrtc_set_media_provider(t->rtc, &provider))) goto done;
	if ((err = esp_webrtc_set_event_handler(t->rtc, onEvent, t))) goto done;
	if ((err = esp_webrtc_start(t->rtc))) goto done;
	running:
	atomic_store(&t->lastPollTick, xTaskGetTickCount());
	while (!atomic_load(&t->stopping) && !atomic_load(&t->failure)) {
		if (probeSink) {
			esp_capture_stream_frame_t frame = {.stream_type = ESP_CAPTURE_STREAM_TYPE_AUDIO};
			while (esp_capture_sink_acquire_frame(probeSink, &frame, true) == ESP_CAPTURE_ERR_OK) {
				atomic_fetch_add(&t->encodedFrames, 1); atomic_store(&t->encodedPts, frame.pts);
				liveCaptureProbePacket(frame.data, frame.size, frame.pts);
				esp_capture_sink_release_frame(probeSink, &frame);
			}
		}
		/* This watchdog runs even when the JS VM aborts or blocks in IPC. */
		if ((TickType_t)(xTaskGetTickCount() - atomic_load(&t->lastPollTick)) > pdMS_TO_TICKS(10000)) {
			t->failureStage = "event_loop_watchdog";
			if (t->rtc) {
				static const char close[] = "{\"type\":\"session.close\"}";
				esp_webrtc_send_custom_data(t->rtc, ESP_WEBRTC_CUSTOM_DATA_VIA_DATA_CHANNEL, (uint8_t *)close, sizeof(close)-1);
				vTaskDelay(pdMS_TO_TICKS(200));
			}
			err = ESP_ERR_TIMEOUT; break;
		}
		LiveMessage msg;
		bool commandReady = xQueueReceive(t->commands, &msg, pdMS_TO_TICKS(20)) == pdPASS;
		if (commandReady) {
			if (msg.type == kAnswer) {
				esp_peer_signaling_msg_t answer = {.type = ESP_PEER_SIGNALING_MSG_SDP, .data = (uint8_t *)msg.data, .size = msg.size};
				err = t->signal.on_msg(&answer, t->signal.ctx);
			}
			else err = esp_webrtc_send_custom_data(t->rtc, ESP_WEBRTC_CUSTOM_DATA_VIA_DATA_CHANNEL, (uint8_t *)msg.data, msg.size);
			free(msg.data);
			if (err && msg.type == kSend && t->audioWithoutControl) { reportControlLost(t); err = 0; }
			if (err) break;
		}
#if MODDEF_PHONECALL_YAW_MAILBOX
		char reply[176];
		PhoneYawReplyKey replyKey;
		int replySize = phoneYawReply(t, reply, sizeof(reply), &replyKey);
		if (replySize > 0 && replySize < sizeof(reply) &&
			!esp_webrtc_send_custom_data(t->rtc, ESP_WEBRTC_CUSTOM_DATA_VIA_DATA_CHANNEL, (uint8_t *)reply, replySize))
			phoneYawReplySent(t, replyKey);
		if (!replySize && !commandReady) sendCameraChunk(t);
#endif
		if (!t->lease) {
			liveAudioMute(audio, atomic_load(&t->muted));
			liveAudioVolume(audio, atomic_load(&t->volume));
		}
		LiveAudioStats stats = {0};
		liveAudioStats(audio, &stats);
		portENTER_CRITICAL(&t->lock);
		t->stats = stats;
		portEXIT_CRITICAL(&t->lock);
		if ((err = liveAudioError(audio))) { t->failureStage = liveAudioStage(audio); break; }
	}
done:
#if MODDEF_PHONECALL_YAW_MAILBOX
	atomic_store(&t->cameraOnline, false);
	discardCameraFrame(t);
	closePhoneYaw(t);
#endif
	if (err) fail(t, err);
	atomic_store(&t->stopping, true);
	if (t->lease) liveAudioDetach(audio);
	else liveAudioStop(audio);
	if (probeSink) esp_capture_stop(provider.capture);
	if (t->rtc) { esp_webrtc_close(t->rtc); t->rtc = NULL; }
	if (!t->lease) liveAudioClose(audio);
	atomic_store(&t->done, true);
	vTaskDelete(NULL);
}
static void releaseAudioLease(AudioLease *lease)
{
	if (!lease || atomic_fetch_sub(&lease->owners, 1) != 1) return;
	liveAudioClose(lease->audio);
	AudioLease *expected = lease;
	atomic_compare_exchange_strong(&audioOwner, &expected, NULL);
	free(lease);
}
static void dispose(LiveTransport *t)
{
#if MODDEF_PHONECALL_YAW_MAILBOX
	discardCameraFrame(t);
	closePhoneYaw(t);
#endif
	LiveMessage msg;
	if (t->events) { while (xQueueReceive(t->events, &msg, 0) == pdPASS) free(msg.data); vQueueDelete(t->events); }
	if (t->commands) { while (xQueueReceive(t->commands, &msg, 0) == pdPASS) free(msg.data); vQueueDelete(t->commands); }
	releaseAudioLease(t->lease);
	LiveTransport *expected = t;
	atomic_compare_exchange_strong(&gOwner, &expected, NULL);
	free(t);
}
void xs_live_transport_destructor(void *data)
{
	LiveTransport *t = data;
	if (!t) return;
	atomic_store(&t->stopping, true);
	while (t->started && !atomic_load(&t->done)) vTaskDelay(pdMS_TO_TICKS(10));
	dispose(t);
}
void xs_live_transport_constructor(xsMachine *the)
{
	LiveTransport *t = calloc(1, sizeof(*t));
	if (!t) xsUnknownError("No memory for WebRTC");
	LiveTransport *expected = NULL;
	if (!atomic_compare_exchange_strong(&gOwner, &expected, t)) {
		free(t);
		xsUnknownError("CoreS3 audio is already in use");
	}
	t->lock = (portMUX_TYPE)portMUX_INITIALIZER_UNLOCKED;
	t->events = xQueueCreate(EVENT_COUNT, sizeof(LiveMessage));
	t->commands = xQueueCreate(COMMAND_COUNT, sizeof(LiveMessage));
	if (!t->events || !t->commands) { dispose(t); xsUnknownError("No memory for WebRTC queues"); }
	atomic_store(&t->volume, 512);
	xsmcSetHostData(xsThis, t);
}
static void initializeMedia(xsMachine *the)
{
	if (!gAdapters) {
		if (stackchanRealtimeMediaInit() != ESP_OK)
			xsUnknownError("Realtime media initialization failed");
		media_lib_thread_set_schedule_cb(scheduler);
		esp_capture_set_thread_scheduler(captureScheduler);
		if (stackchanRealtimeCodecInit() != ESP_AUDIO_ERR_OK)
			xsUnknownError("Realtime codec registration failed");
		gAdapters = true;
	}
}

void xs_live_audio_lease_destructor(void *data) { releaseAudioLease(data); }
void xs_live_audio_lease_open(xsMachine *the)
{
	AudioLease *lease = calloc(1, sizeof(*lease));
	if (!lease) xsUnknownError("No memory for audio lease");
	AudioLease *expected = NULL;
	if (!atomic_compare_exchange_strong(&audioOwner, &expected, lease)) {
		free(lease); xsUnknownError("Audio device busy");
	}
	atomic_store(&lease->owners, 1);
	xsTry {
		initializeMedia(the);
		if (liveAudioOpen(&lease->audio, &lease->provider, xsmcArgc && xsmcToBoolean(xsArg(0)))) xsUnknownError("Cannot open CoreS3 duplex audio");
	}
	xsCatch { releaseAudioLease(lease); xsThrow(xsException); }
	xsmcSetHostData(xsThis, lease);
}
void xs_live_audio_lease_input(xsMachine *the)
{
	AudioLease *lease = xsmcGetHostData(xsThis);
	if (!lease) xsUnknownError("Audio lease closed");
	liveAudioMute(lease->audio, !xsmcToBoolean(xsArg(0)));
}
void xs_live_audio_lease_volume(xsMachine *the)
{
	AudioLease *lease = xsmcGetHostData(xsThis);
	if (!lease) xsUnknownError("Audio lease closed");
	double volume = xsmcToNumber(xsArg(0));
	if (!(volume >= 0 && volume <= 1)) xsRangeError("Invalid volume");
	liveAudioVolume(lease->audio, (unsigned)(volume * 1024));
}
void xs_live_audio_lease_fence(xsMachine *the)
{
	AudioLease *lease = xsmcGetHostData(xsThis);
	if (!lease) xsUnknownError("Audio lease closed");
	liveAudioFence(lease->audio, xsmcToBoolean(xsArg(0)));
}
void xs_live_audio_lease_quiet(xsMachine *the)
{
	AudioLease *lease = xsmcGetHostData(xsThis);
	if (!lease || liveAudioError(lease->audio)) xsUnknownError("Audio device failed");
	xsmcSetBoolean(xsResult, liveAudioQuiet(lease->audio));
}
void xs_live_audio_lease_close(xsMachine *the)
{
	AudioLease *lease = xsmcGetHostData(xsThis);
	if (!lease) return;
	if (atomic_load(&lease->owners) != 1) xsUnknownError("Audio lease still in use");
	xsmcSetHostData(xsThis, NULL);
	releaseAudioLease(lease);
}

void xs_live_transport_start(xsMachine *the)
{
	LiveTransport *t = xsmcGetHostData(xsThis);
	if (!t || t->started || atomic_load(&t->stopping)) xsUnknownError("Transport cannot start");
	initializeMedia(the);
	t->audioWithoutControl = xsmcArgc > 2 && xsmcToBoolean(xsArg(2));
	t->captureOnly = xsmcArgc && xsmcToBoolean(xsArg(0));
	if (xsmcArgc >= 2 && xsmcTypeOf(xsArg(1)) == xsReferenceType) {
		AudioLease *lease = xsmcGetHostData(xsArg(1));
		if (!lease || lease != atomic_load(&audioOwner)) xsUnknownError("Invalid audio lease");
		atomic_fetch_add(&lease->owners, 1);
		t->lease = lease;
	} else if (!t->captureOnly) xsUnknownError("WebRTC requires a duplex audio lease");
	else if (atomic_load(&audioOwner)) xsUnknownError("Audio device busy");
	t->started = true;
	if (xTaskCreatePinnedToCore(worker, "live_peer", 12288, t, 10, NULL, 1) != pdPASS) {
		t->started = false;
		releaseAudioLease(t->lease);
		t->lease = NULL;
		xsUnknownError("No memory for WebRTC task");
	}
}
static void command(xsMachine *the, int type)
{
	LiveTransport *t = xsmcGetHostData(xsThis);
	if (!t || !t->started || atomic_load(&t->stopping)) xsUnknownError("Transport is closed");
	const char *text = xsmcToString(xsArg(0));
	int size = strlen(text);
	if (!size || size > 65536) xsRangeError("Invalid message size");
	LiveMessage msg = {.type = type, .size = size, .data = malloc(size + 1)};
	if (!msg.data) xsUnknownError("No memory for message");
	memcpy(msg.data, text, size + 1);
	if (xQueueSend(t->commands, &msg, 0) != pdPASS) {
		free(msg.data);
		if (type == kAnswer) xsUnknownError("WebRTC command queue full");
		xsmcSetBoolean(xsResult, false);
		return;
	}
	xsmcSetBoolean(xsResult, true);
}
void xs_live_transport_answer(xsMachine *the) { command(the, kAnswer); }
void xs_live_transport_send(xsMachine *the) { command(the, kSend); }
void xs_live_transport_offer_camera_frame(xsMachine *the)
{
	xsmcSetFalse(xsResult);
#if MODDEF_PHONECALL_YAW_MAILBOX
	LiveTransport *t = xsmcGetHostData(xsThis);
	if (!t || atomic_load(&t->stopping)) return;
	if (!atomic_load(&t->cameraOnline)) {
		if (!atomic_fetch_add(&t->cameraOffline, 1)) modLog("[phone-camera] transport waiting for DataChannel");
		return;
	}
	if (atomic_load(&t->cameraFrame)) {
		if (!atomic_fetch_add(&t->cameraBusy, 1)) modLog("[phone-camera] transport frame slot busy");
		return;
	}
	void *data;
	xsUnsignedValue size;
	xsmcGetBufferReadable(xsArg(0), &data, &size);
	if (size != kCameraFrameBytes) return;
	CameraPreviewFrame *frame = heap_caps_malloc(sizeof(*frame), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
	if (!frame) return;
	frame->generation = atomic_load(&t->cameraGeneration);
	memcpy(frame->data, data, size);
	CameraPreviewFrame *expected = NULL;
	if (!atomic_load(&t->cameraOnline) || !atomic_compare_exchange_strong(&t->cameraFrame, &expected, frame)) {
		free(frame);
		return;
	}
	atomic_fetch_add(&t->cameraOffers, 1);
	xsmcSetTrue(xsResult);
#endif
}
void xs_live_transport_clear_camera_frame(xsMachine *the)
{
#if MODDEF_PHONECALL_YAW_MAILBOX
	LiveTransport *t = xsmcGetHostData(xsThis);
	if (t) atomic_fetch_add(&t->cameraGeneration, 1);
#endif
}
void xs_live_transport_mute(xsMachine *the)
{
	LiveTransport *t = xsmcGetHostData(xsThis);
	if (!t) xsUnknownError("Transport is closed");
	atomic_store(&t->muted, xsmcToBoolean(xsArg(0)));
}
void xs_live_transport_volume(xsMachine *the)
{
	LiveTransport *t = xsmcGetHostData(xsThis);
	if (!t) xsUnknownError("Transport is closed");
	xsNumberValue value = xsmcToNumber(xsArg(0));
	if (!(value >= 0 && value <= 1)) xsRangeError("Invalid volume");
	atomic_store(&t->volume, (unsigned)(value * 1024));
}
void xs_live_transport_bind_yaw(xsMachine *the)
{
#if MODDEF_PHONECALL_YAW_MAILBOX
	LiveTransport *t = xsmcGetHostData(xsThis);
	const char *id = xsmcToString(xsArg(0));
	if (!t || t->started || strlen(id) != 36) xsRangeError("Invalid yaw session");
	for (size_t i = 0; i < 36; ++i)
		if (!strchr("0123456789abcdef-", id[i])) xsRangeError("Invalid yaw session");
	bindPhoneYaw(t, id);
	xsmcSetTrue(xsResult);
#else
	xsmcSetFalse(xsResult);
#endif
}
void xs_live_transport_unbind_yaw(xsMachine *the)
{
#if MODDEF_PHONECALL_YAW_MAILBOX
	LiveTransport *t = xsmcGetHostData(xsThis);
	if (t) closePhoneYaw(t);
#endif
}
void xs_live_transport_close(xsMachine *the)
{
	xs_live_transport_unbind_yaw(the);
	LiveTransport *t = xsmcGetHostData(xsThis);
	if (!t) return;
	atomic_store(&t->stopping, true);
	if (!t->started) atomic_store(&t->done, true);
}
void xs_live_transport_read(xsMachine *the)
{
	LiveTransport *t = xsmcGetHostData(xsThis);
	if (!t) return;
	atomic_store(&t->lastPollTick, xTaskGetTickCount());
	LiveMessage msg = {0};
	if (xQueueReceive(t->events, &msg, 0) == pdPASS) atomic_fetch_sub(&t->queuedBytes, msg.size);
	else if (!t->errorRead && atomic_load(&t->failure)) { msg.type = kError; msg.code = atomic_load(&t->failure); t->errorRead = true; }
	else if (!atomic_load(&t->done)) return;
	/* Queue storage belongs to native memory and is independent of XS GC.
	 * Free it even if constructing the JavaScript string throws. */
	xsTry {
		xsmcVars(1);
		xsmcSetNewObject(xsResult);
		xsmcSetString(xsVar(0), msg.type == kOffer ? "offer" : msg.type == kMessage ? "message" : msg.type == kError ? "error" : msg.type == kControlLost ? "control-disconnected" : msg.type == kDisconnected ? "disconnected" : "released");
		xsmcSet(xsResult, xsID("type"), xsVar(0));
		if (msg.data) {
			xsmcSetString(xsVar(0), msg.data);
			xsmcSet(xsResult, xsID(msg.type == kOffer ? "sdp" : "data"), xsVar(0));
		}
		if (msg.type == kError) {
			xsmcSetInteger(xsVar(0), msg.code); xsmcSet(xsResult, xsID("code"), xsVar(0));
			xsmcSetString(xsVar(0), t->failureStage ? t->failureStage : "webrtc"); xsmcSet(xsResult, xsID("stage"), xsVar(0));
		}
	}
	xsCatch { free(msg.data); xsThrow(xsException); }
	free(msg.data);
}
void xs_live_transport_release(xsMachine *the)
{
	LiveTransport *t = xsmcGetHostData(xsThis);
	if (!t) return;
	if (!atomic_load(&t->done)) xsUnknownError("Transport is still running");
	xsmcSetHostData(xsThis, NULL);
	dispose(t);
}
void xs_live_transport_stats(xsMachine *the)
{
	LiveTransport *t = xsmcGetHostData(xsThis);
	if (!t) return;
	LiveAudioStats stats;
	portENTER_CRITICAL(&t->lock);
	stats = t->stats;
	portEXIT_CRITICAL(&t->lock);
	xsmcVars(1);
	xsmcSetNewObject(xsResult);
#define STAT(name, value) xsmcSetNumber(xsVar(0), value); xsmcSet(xsResult, xsID(name), xsVar(0))
	STAT("capturedSamples", stats.captured);
	STAT("sourceSamples", stats.sourceSamples);
	STAT("requestedRate", stats.requestedRate);
	STAT("requestedChannels", stats.requestedChannels);
	STAT("sourceFrameBytes", stats.sourceFrameBytes);
	STAT("encodedFrames", atomic_load(&t->encodedFrames));
	STAT("encodedPts", atomic_load(&t->encodedPts));
	STAT("peerEvents", atomic_load(&t->peerEvents));
	STAT("lastPeerEvent", atomic_load(&t->lastPeerEvent));
	STAT("dataMessages", atomic_load(&t->dataMessages));
#if MODDEF_PHONECALL_YAW_MAILBOX
	STAT("cameraOffers", atomic_load(&t->cameraOffers));
	STAT("cameraOffline", atomic_load(&t->cameraOffline));
	STAT("cameraBusy", atomic_load(&t->cameraBusy));
	STAT("cameraChunks", atomic_load(&t->cameraChunks));
	STAT("cameraFrames", atomic_load(&t->cameraFrames));
	STAT("cameraSendErrors", atomic_load(&t->cameraSendErrors));
	STAT("cameraSendError", atomic_load(&t->cameraSendError));
#endif
	STAT("renderedSamples", stats.rendered);
	STAT("audibleMs", stats.audibleMs);
	STAT("underruns", stats.underruns);
	STAT("overruns", stats.overruns);
	STAT("micLevel", stats.micLevel);
	STAT("cleanLevel", stats.cleanLevel);
	STAT("referenceLevel", stats.referenceLevel);
	STAT("outputIdleMs", stats.outputIdleMs);
	STAT("silenceMs", stats.silenceMs);
	STAT("maxSilenceMs", stats.maxSilenceMs);
	STAT("freeHeap", heap_caps_get_free_size(MALLOC_CAP_8BIT));
	STAT("freeInternalHeap", heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
#undef STAT
}

// Optional task diagnostics are supplied by the measurement build.
__attribute__((weak)) void xs_live_transport_diagnostics(xsMachine *the) {}
