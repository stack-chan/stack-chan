// Copyright (c) 2026 Shinya Ishikawa
// SPDX-License-Identifier: Apache-2.0

#include "xsHost.h"
#include "xsmc.h"
#include "mc.defines.h"
#include "esp_timer.h"
#include "io-performance.h"
#include "esp_webrtc.h"
#include "liveAudio.h"
#include "gemini-peer.h"
#include "audio-gates.h"
#include "driver/i2s_std.h"
#include "esp_heap_caps.h"
#include "audio_render.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/stream_buffer.h"
#include <stdlib.h>
#include <string.h>

/* Ordinary CoreS3 and M5StackChan CoreS3 share the AW88298/ES7210 duplex
 * bus, initialized by the SDK's CoreS3 setup. Use the selected board's pins
 * so the native transport and normal playback/recording cannot diverge. */
_Static_assert(MODDEF_AUDIOOUT_I2S_NUM == MODDEF_AUDIOIN_I2S_NUM,
	"WebRTC requires a shared CoreS3 I2S controller");
_Static_assert(MODDEF_AUDIOOUT_I2S_BCK_PIN == MODDEF_AUDIOIN_I2S_BCK_PIN &&
	MODDEF_AUDIOOUT_I2S_LR_PIN == MODDEF_AUDIOIN_I2S_LR_PIN &&
	MODDEF_AUDIOOUT_I2S_MCK_PIN == MODDEF_AUDIOIN_I2S_MCK_PIN,
	"WebRTC requires shared CoreS3 I2S clocks");
_Static_assert(MODDEF_AUDIOIN_I2S_FORMAT_I2S == 1,
	"WebRTC requires the CoreS3 ES7210 Philips I2S format");

static esp_err_t measuredWrite(i2s_chan_handle_t handle, const void *data, size_t size, size_t *written, uint32_t timeout) {
  esp_err_t err = i2s_channel_write(handle, data, size, written, timeout);
  if (!err && *written) stackchanAudioProgress(0, esp_timer_get_time());
  return err;
}
static esp_err_t measuredRead(i2s_chan_handle_t handle, void *data, size_t size, size_t *received, uint32_t timeout) {
  esp_err_t err = i2s_channel_read(handle, data, size, received, timeout);
  if (!err && *received) stackchanAudioProgress(1, esp_timer_get_time());
  return err;
}
// Stream buffers are copied by the CPU, never handed to I2S DMA. FreeRTOS's
// dynamic allocator would place all 25.6 KB in internal RAM. Keep only its
// control blocks internal, and put sample storage in PSRAM.


static struct {
  StaticStreamBuffer_t control;
  uint8_t *data;
  StreamBufferHandle_t handle;
} streams[2];
static StreamBufferHandle_t audioStreamCreate(size_t size, size_t trigger) {
  for (int i = 0; i < 2; i++) if (!streams[i].handle) {
    streams[i].data = heap_caps_malloc(size + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!streams[i].data) return NULL;
    // Static creation uses the supplied byte count, including its empty slot.
    streams[i].handle = xStreamBufferCreateStatic(size + 1, trigger, streams[i].data, &streams[i].control);
    if (!streams[i].handle) {free(streams[i].data); streams[i].data = NULL;}
    return streams[i].handle;
  }
  return NULL;
}
static void audioStreamDelete(StreamBufferHandle_t handle) {
  vStreamBufferDelete(handle);
  for (int i = 0; i < 2; i++) if (streams[i].handle == handle) {
    free(streams[i].data); streams[i].data = NULL; streams[i].handle = NULL;
    break;
  }
}

static portMUX_TYPE audioLock = portMUX_INITIALIZER_UNLOCKED;
static LiveAudio *activeAudio;
static atomic_flag streamBuffersOwned = ATOMIC_FLAG_INIT;
static atomic_bool quiesceAudio;
extern esp_err_t stackchanMediaAdapter(void);
extern int stackchanInstallOpusPolicy(void);

/* The board codec is configured before capture. This module owns BOTH I2S
 * directions for the entire session; do not open device.audio at the same time.
 * Three 10 ms DMA buffers separate a submitted sample from the capture clock.
 * The reference meter receives the software-volume-adjusted samples, including silence. */
#define PCM_RATE 16000
#define SAMPLES_PER_MS (PCM_RATE / 1000)
#define BLOCK (10 * SAMPLES_PER_MS)
#define STOP_CUE_FRAMES (265 * SAMPLES_PER_MS)
/* 16 kHz, 990 Hz for 90 ms, 25 ms gap, then 660 Hz for 150 ms.
 * Short attack/release ramps avoid clicks at the note boundaries. */
static int stopCueSample(unsigned frame)
{
	unsigned hz = 990, length = 90 * SAMPLES_PER_MS;
	if (frame >= 115 * SAMPLES_PER_MS) {
		frame -= 115 * SAMPLES_PER_MS;
		hz = 660;
		length = 150 * SAMPLES_PER_MS;
	}
	if (frame >= length) return 0;
	int phase = (int)(frame * hz % PCM_RATE);
	int sample = 12000 - abs(phase - PCM_RATE / 2) * 3;
	unsigned edge = frame < length - frame ? frame : length - frame;
	return edge < (3 * SAMPLES_PER_MS) ? sample * (int)edge / (3 * SAMPLES_PER_MS) : sample;
}
#define DMA_BLOCKS 3
#define CAPTURE_BYTES 6400
#define PLAYBACK_BYTES (200 * SAMPLES_PER_MS * 2)
#define PLAYBACK_BLOCK_MS 10
#define PLAYBACK_IDLE_MS 500
#if defined(MODDEF_LIVEAUDIO_PREFILL) && MODDEF_LIVEAUDIO_PREFILL
#define PLAYBACK_PREFILL_BLOCKS (MODDEF_LIVEAUDIO_PREFILL / PLAYBACK_BLOCK_MS)
#if MODDEF_LIVEAUDIO_PREFILL < PLAYBACK_BLOCK_MS || MODDEF_LIVEAUDIO_PREFILL % PLAYBACK_BLOCK_MS \
    || PLAYBACK_PREFILL_BLOCKS > PLAYBACK_BYTES / (BLOCK * 2)
#error "liveaudio.prefill must be zero or a multiple of the PCM block duration that fits the playback buffer"
#endif
#define PLAYBACK_RESET_BLOCKS (PLAYBACK_IDLE_MS / PLAYBACK_BLOCK_MS)
#endif

struct LiveAudio {
	esp_capture_audio_src_if_t source;
	esp_capture_handle_t capture;
	av_render_handle_t player;
	audio_render_handle_t render;
	i2s_chan_handle_t tx, rx;
	StreamBufferHandle_t input, output;

	atomic_bool stopping, done, reading, muted;
	atomic_bool turnEnded, flushing, discardPending;
	atomic_uint playbackStop, quietBlocks;
	atomic_bool cueRequested;
	atomic_uint volume, captured, rendered, underruns, overruns, sourceSamples;
	atomic_uint requestedRate, requestedChannels, sourceFrameBytes;
	atomic_uint micLevel, cleanLevel, referenceLevel;
	atomic_uint outputIdleMs, silenceMs, maxSilenceMs;
	/* Zero until the WebRTC capture callback has passed a frame through the gate. */
	atomic_uint inputReadySinceMs;
	atomic_uint audibleMs;
	atomic_int error;
	bool taskStarted, txEnabled, rxEnabled;
	uint32_t pts;
	_Atomic(const char *) stage;
	int16_t *buffers;
};

static esp_capture_err_t sourceOpen(esp_capture_audio_src_if_t *s) { return ESP_CAPTURE_ERR_OK; }
static esp_capture_err_t sourceCodecs(esp_capture_audio_src_if_t *s, const esp_capture_format_id_t **codecs, uint8_t *count)
{
	static const esp_capture_format_id_t pcm = ESP_CAPTURE_FMT_ID_PCM;
	*codecs = &pcm; *count = 1;
	return ESP_CAPTURE_ERR_OK;
}
static esp_capture_err_t sourceNegotiate(esp_capture_audio_src_if_t *s, esp_capture_audio_info_t *in, esp_capture_audio_info_t *out)
{
	LiveAudio *a = (LiveAudio *)s;
	atomic_store(&a->requestedRate, in->sample_rate); atomic_store(&a->requestedChannels, in->channel);
	if (in->format_id != ESP_CAPTURE_FMT_ID_PCM) return ESP_CAPTURE_ERR_NOT_SUPPORTED;
	*out = (esp_capture_audio_info_t){.format_id = ESP_CAPTURE_FMT_ID_PCM, .sample_rate = PCM_RATE, .channel = 1, .bits_per_sample = 16};
	return ESP_CAPTURE_ERR_OK;
}
static esp_capture_err_t sourceStart(esp_capture_audio_src_if_t *s)
{
	LiveAudio *a = (LiveAudio *)s;
	a->pts = 0;
	atomic_store(&a->inputReadySinceMs, 0);
	atomic_store(&a->reading, true);
	return ESP_CAPTURE_ERR_OK;
}
/* Optional application DSP/test source. Runs on the native capture task, never
 * the JS event loop. Implementations must be bounded and non-blocking. */
__attribute__((weak)) void liveAudioTransformCapture(int16_t *samples, size_t count) {}
static esp_capture_err_t sourceRead(esp_capture_audio_src_if_t *s, esp_capture_stream_frame_t *frame)
{
	LiveAudio *a = (LiveAudio *)s;
	int offset = 0;
	atomic_store(&a->sourceFrameBytes, frame->size);
	while (offset < frame->size && atomic_load(&a->reading) && !atomic_load(&a->stopping))
		offset += xStreamBufferReceive(a->input, frame->data + offset, frame->size - offset, pdMS_TO_TICKS(50));
	if (offset != frame->size) return ESP_CAPTURE_ERR_NOT_SUPPORTED;
	/* Check the gate and publish readiness as one operation with respect to mute. */
	portENTER_CRITICAL(&audioLock);
	bool pass = !atomic_load(&a->muted) && atomic_load(&a->outputIdleMs) >= PLAYBACK_IDLE_MS;
	if (!pass) atomic_store(&a->inputReadySinceMs, 0);
	else if (!atomic_load(&a->inputReadySinceMs))
		atomic_store(&a->inputReadySinceMs, (unsigned)(esp_timer_get_time() / 1000));
	portEXIT_CRITICAL(&audioLock);
	if (pass) liveAudioTransformCapture((int16_t *)frame->data, frame->size / 2);
	else memset(frame->data, 0, frame->size);
	atomic_fetch_add(&a->sourceSamples, frame->size / 2);
	frame->pts = a->pts / SAMPLES_PER_MS;
	a->pts += frame->size / 2;
	return ESP_CAPTURE_ERR_OK;
}
static esp_capture_err_t sourceStop(esp_capture_audio_src_if_t *s)
{
	atomic_store(&((LiveAudio *)s)->reading, false);
	return ESP_CAPTURE_ERR_OK;
}
static audio_render_handle_t renderInit(void *cfg, int size) { return *(LiveAudio **)cfg; }
static int renderOpen(audio_render_handle_t h, av_render_audio_frame_info_t *info)
{
	return (info->sample_rate == PCM_RATE && info->channel == 1 && info->bits_per_sample == 16) ? 0 : -1;
}
static int renderWrite(audio_render_handle_t h, av_render_audio_frame_t *frame)
{
	LiveAudio *a = h;
	int offset = 0;
	while (offset < frame->size && !atomic_load(&a->stopping)) {
		bool flushing = atomic_load(&a->flushing);
		LiveRenderAction action = liveRenderAction(atomic_load(&a->playbackStop), flushing, atomic_load(&a->discardPending));
		if (action == LIVE_DROP) return 0;
		if (action == LIVE_WAIT) {
			if (atomic_load(&a->error) || atomic_load(&a->done)) return -1;
			vTaskDelay(1);
			continue;
		}
		offset += xStreamBufferSend(a->output, frame->data + offset, frame->size - offset, pdMS_TO_TICKS(10));
	}
	return offset == frame->size ? 0 : -1;
}
static int renderLatency(audio_render_handle_t h, uint32_t *ms)
{
	LiveAudio *a = h;
	*ms = xStreamBufferBytesAvailable(a->output) / (2 * SAMPLES_PER_MS) + DMA_BLOCKS * 10;
	return 0;
}
static int renderInfo(audio_render_handle_t h, av_render_audio_frame_info_t *info)
{
	*info = (av_render_audio_frame_info_t){.sample_rate = PCM_RATE, .channel = 1, .bits_per_sample = 16};
	return 0;
}
static int renderClose(audio_render_handle_t h) { return 0; }
static void renderDeinit(audio_render_handle_t h) {}

static void audioTask(void *ctx)
{
	LiveAudio *a = ctx;
	int16_t *tx = a->buffers, *rx = tx + BLOCK * 2;
	int16_t *reference = rx + BLOCK * 2;
	int16_t *clean = reference + BLOCK * DMA_BLOCKS;
	int delay = 0;
	unsigned cueFrame = 0;
	unsigned idle = 1000, gap = 0;
	bool gapActive = false;
#if defined(MODDEF_LIVEAUDIO_PREFILL) && MODDEF_LIVEAUDIO_PREFILL
	unsigned emptyBlocks = PLAYBACK_RESET_BLOCKS, prefillBlocks = 0;
#endif
	while (!atomic_load(&a->stopping)) {
		/* Non-blocking dequeue: the clock must keep running between utterances. */
		unsigned playbackStop = atomic_load(&a->playbackStop);
		bool waitForPcm = false;
		if (atomic_load(&a->discardPending)) {
			/* Keep this task the sole reader of the playout stream. */
			size_t pending = xStreamBufferBytesAvailable(a->output);
			while (pending) {
				size_t n = xStreamBufferReceive(a->output, tx, pending > BLOCK * 2 ? BLOCK * 2 : pending, 0);
				if (!n) break;
				pending -= n;
			}
			atomic_store(&a->discardPending, false);
		}
#if defined(MODDEF_LIVEAUDIO_PREFILL) && MODDEF_LIVEAUDIO_PREFILL
		/* Prime at the start of playback. Keep the I2S clock running, and
		 * drain the remaining PCM immediately when closing the session. */
		if (!playbackStop && emptyBlocks == PLAYBACK_RESET_BLOCKS && prefillBlocks < PLAYBACK_PREFILL_BLOCKS) {
			size_t available = xStreamBufferBytesAvailable(a->output);
			if (available && available < PLAYBACK_PREFILL_BLOCKS * BLOCK * 2) {
				prefillBlocks++;
				waitForPcm = true;
			}
		}
		size_t got = waitForPcm ? 0 : xStreamBufferReceive(a->output, tx, BLOCK * 2, 0);
		if (got) {
			emptyBlocks = 0;
			prefillBlocks = 0;
		} else if (emptyBlocks < PLAYBACK_RESET_BLOCKS) {
			emptyBlocks++;
		}
#else
		size_t got = xStreamBufferReceive(a->output, tx, BLOCK * 2, 0);
#endif
		if (playbackStop == 2 || atomic_load(&a->flushing) || atomic_load(&a->discardPending)) got = 0;
		bool endedAndDrained = atomic_load(&a->turnEnded) && !got && !waitForPcm && !xStreamBufferBytesAvailable(a->output);
		if (!playbackStop && !waitForPcm && !endedAndDrained && got < BLOCK * 2 && idle < PLAYBACK_IDLE_MS) {
			if (!gapActive) atomic_fetch_add(&a->underruns, 1);
			gapActive = true; gap += PLAYBACK_BLOCK_MS;
			atomic_fetch_add(&a->silenceMs, PLAYBACK_BLOCK_MS);
			if (gap > atomic_load(&a->maxSilenceMs)) atomic_store(&a->maxSilenceMs, gap);
		} else { gapActive = false; gap = 0; }
		memset((uint8_t *)tx + got, 0, BLOCK * 2 - got);
		bool pending = atomic_load(&a->cueRequested);
		bool cue = pending && cueFrame < STOP_CUE_FRAMES;
		if (cue) {
			for (int i = 0; i < BLOCK; i++) tx[i] = stopCueSample(cueFrame + i);
		}
		bool audible = false;
		size_t samples = cue ? BLOCK : got / 2;
		for (size_t i = 0; i < samples; i++) if (abs(tx[i]) > 32) { audible = true; break; }
		if (audible) atomic_fetch_add(&a->audibleMs, 10);
		idle = playbackIdleMs(idle, audible, got == BLOCK * 2, endedAndDrained);
		atomic_store(&a->outputIdleMs, idle);
		unsigned volume = atomic_load(&a->volume);
		/* One writer for both lanes. The reference meter below follows the final mix. */
		for (int i = BLOCK - 1; i >= 0; i--) {
			int16_t sample = (int32_t)tx[i] * volume / 1024;
			tx[i * 2] = tx[i * 2 + 1] = sample;
		}
		size_t written = 0, received = 0;
		int err = measuredWrite(a->tx, tx, BLOCK * 4, &written, 200);
		if (pending && !err) {
			cueFrame += BLOCK;
			if (cueFrame >= STOP_CUE_FRAMES + DMA_BLOCKS * BLOCK) atomic_store(&a->cueRequested, false);
		}
		if (!err) err = measuredRead(a->rx, rx, BLOCK * 4, &received, 200);
		if (err || received != BLOCK * 4 || written != BLOCK * 4) {
			a->stage = written != BLOCK * 4 ? "i2s_write" : "i2s_read";
			atomic_store(&a->error, err ? err : ESP_ERR_INVALID_SIZE);
			break;
		}
		atomic_fetch_add(&a->rendered, got / 2);
		/* The remote shutdown fence covers speech only. The lease drains the cue separately. */
		if (playbackStop && !got) atomic_fetch_add(&a->quietBlocks, 1);
		else atomic_store(&a->quietBlocks, 0);
		unsigned micLevel = 0, referenceLevel = 0;
		for (int i = 0; i < BLOCK; i++) {
			clean[i] = rx[i * 2];
			micLevel += abs(clean[i]);
			referenceLevel += abs(reference[delay]);
			reference[delay] = tx[i * 2];
			delay = (delay + 1) % (BLOCK * DMA_BLOCKS);
		}
		atomic_store(&a->micLevel, micLevel / BLOCK);
		atomic_store(&a->referenceLevel, referenceLevel / BLOCK);
		/* Gate locally before the server acknowledges mute. */
		bool playing = idle < PLAYBACK_IDLE_MS;
		if (playing) atomic_store(&a->inputReadySinceMs, 0);
		atomic_store(&a->cleanLevel, playing ? 0 : micLevel / BLOCK);
		if (playing || atomic_load(&a->muted)) memset(clean, 0, BLOCK * 2);
		if (atomic_load(&a->reading)) {
			if (xStreamBufferSpacesAvailable(a->input) >= BLOCK * 2)
				xStreamBufferSend(a->input, clean, BLOCK * 2, 0);
			else atomic_fetch_add(&a->overruns, 1);
		}
		atomic_fetch_add(&a->captured, BLOCK);
	}
	atomic_store(&a->done, true);
	vTaskDelete(NULL);
}

static int prepareAudio(LiveAudio **out, esp_webrtc_media_provider_t *provider, bool activate)
{
	if (atomic_flag_test_and_set(&streamBuffersOwned)) return ESP_ERR_INVALID_STATE;
	int err = stackchanMediaAdapter();
	if (!err) err = stackchanInstallOpusPolicy();
	if (err) { atomic_flag_clear(&streamBuffersOwned); return err; }
	LiveAudio *a = calloc(1, sizeof(*a));
	if (!a) { atomic_flag_clear(&streamBuffersOwned); return ESP_ERR_NO_MEM; }
	*out = a;
	atomic_init(&a->muted, !activate);
	atomic_store(&a->volume, 512);
	a->source = (esp_capture_audio_src_if_t){.open = sourceOpen, .get_support_codecs = sourceCodecs,
		.negotiate_caps = sourceNegotiate, .start = sourceStart, .read_frame = sourceRead,
		.abort = sourceStop, .stop = sourceStop, .close = sourceStop};
	a->stage = "audio_buffers";
	a->input = audioStreamCreate(CAPTURE_BYTES, 1);
	a->output = audioStreamCreate(PLAYBACK_BYTES, 1);
	if (!a->input || !a->output) return ESP_ERR_NO_MEM;
	atomic_store(&a->outputIdleMs, 1000);
	a->buffers = heap_caps_aligned_calloc(16, BLOCK * (5 + DMA_BLOCKS), sizeof(int16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
	if (!a->buffers) return ESP_ERR_NO_MEM;
	if (activate && (err = liveAudioActivate(a))) return err;
	esp_capture_cfg_t capture = {.sync_mode = ESP_CAPTURE_SYNC_MODE_AUDIO, .audio_src = &a->source};
	a->stage = "capture_open";
	if ((err = esp_capture_open(&capture, &a->capture))) return err;
	audio_render_cfg_t render = {.ops = {.init = renderInit, .open = renderOpen, .write = renderWrite,
		.get_latency = renderLatency, .get_frame_info = renderInfo, .close = renderClose, .deinit = renderDeinit},
		.cfg = &a, .cfg_size = sizeof(a)};
	a->stage = "render_alloc";
	a->render = audio_render_alloc_handle(&render);
	if (!a->render) return ESP_ERR_NO_MEM;
	av_render_cfg_t player = {.audio_render = a->render, .audio_raw_fifo_size = 16384, .audio_render_fifo_size = 32768};
	a->stage = "render_open";
	a->player = av_render_open(&player);
	if (!a->player) return ESP_ERR_NO_MEM;
	av_render_audio_frame_info_t info;
	renderInfo(a, &info);
	a->stage = "render_format";
	/* av_render 1.1.0 at c865084 assigns aud_fix_info but unconditionally
	 * returns WRONG_STATE. Accept that known return only for this setter. */
	err = av_render_set_fixed_frame_info(a->player, &info);
	if (err && err != ESP_MEDIA_ERR_WRONG_STATE) return err;
	provider->capture = a->capture;
	provider->player = a->player;
	return 0;
}
int liveAudioPrepare(LiveAudio **out, esp_webrtc_media_provider_t *provider)
{
	return prepareAudio(out, provider, false);
}
int liveAudioOpen(LiveAudio **out, esp_webrtc_media_provider_t *provider)
{
	return prepareAudio(out, provider, true);
}
int liveAudioActivate(LiveAudio *a)
{
	if (!a || a->tx || a->rx || atomic_load(&a->stopping)) return ESP_ERR_INVALID_STATE;
	atomic_store(&quiesceAudio, false);
	stackchanAudioReset();
	i2s_chan_config_t channel = I2S_CHANNEL_DEFAULT_CONFIG(
		MODDEF_AUDIOOUT_I2S_NUM,
		I2S_ROLE_MASTER);
	channel.dma_desc_num = DMA_BLOCKS;
	channel.dma_frame_num = BLOCK;
	channel.auto_clear = true;
	a->stage = "i2s_new_channel";
	int err = i2s_new_channel(&channel, &a->tx, &a->rx);
	if (err) return err;
	i2s_std_config_t config = {
		.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(PCM_RATE),
		.slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
		.gpio_cfg = {.mclk = MODDEF_AUDIOOUT_I2S_MCK_PIN,
			.bclk = MODDEF_AUDIOOUT_I2S_BCK_PIN, .ws = MODDEF_AUDIOOUT_I2S_LR_PIN,
			.dout = MODDEF_AUDIOOUT_I2S_DATAOUT_PIN, .din = MODDEF_AUDIOIN_I2S_DATAIN}
	};
	a->stage = "i2s_init_tx";
	if ((err = i2s_channel_init_std_mode(a->tx, &config))) return err;
	a->stage = "i2s_init_rx";
	if ((err = i2s_channel_init_std_mode(a->rx, &config))) return err;
	a->stage = "i2s_enable_rx";
	if ((err = i2s_channel_enable(a->rx))) return err;
	a->rxEnabled = true;
	a->stage = "i2s_enable_tx";
	if ((err = i2s_channel_enable(a->tx))) return err;
	a->txEnabled = true;
	a->stage = "audio_task";
	if (xTaskCreatePinnedToCore(audioTask, "live_audio", 8192, a, 20, NULL, 0) != pdPASS) return ESP_ERR_NO_MEM;
	a->taskStarted = true;
	portENTER_CRITICAL(&audioLock);
	activeAudio = a;
	portEXIT_CRITICAL(&audioLock);
	return 0;
}
bool liveAudioStopCue(LiveAudio *a)
{
	if (!a || atomic_load(&a->stopping) || atomic_load(&a->error) || atomic_load(&a->playbackStop)) return false;
	portENTER_CRITICAL(&audioLock);
	atomic_store(&a->muted, true);
	atomic_store(&a->inputReadySinceMs, 0);
	atomic_store(&a->cueRequested, true);
	portEXIT_CRITICAL(&audioLock);
	liveAudioFence(a, true);
	return true;
}
void liveAudioTurnEnded(LiveAudio *a, bool ended)
{
	atomic_store(&a->turnEnded, ended);
}
void liveAudioInterruptTurn(LiveAudio *a)
{
	atomic_store(&a->flushing, true);
	av_render_flush(a->player);
	atomic_store(&a->discardPending, true);
	atomic_store(&a->flushing, false);
}
void liveAudioFence(LiveAudio *a, bool discard)
{
	if (discard) atomic_store(&a->playbackStop, 2);
	else {
		unsigned open = 0;
		atomic_compare_exchange_strong(&a->playbackStop, &open, 1);
	}
}
bool liveAudioCuePending(LiveAudio *a)
{
	return atomic_load(&a->cueRequested) && !atomic_load(&a->error) && !atomic_load(&a->stopping);
}
bool liveAudioQuiet(LiveAudio *a)
{
	return atomic_load(&a->quietBlocks) > DMA_BLOCKS;
}
void liveAudioDetach(LiveAudio *a)
{
	atomic_store(&a->reading, false);
	liveAudioFence(a, false);
}
void liveAudioStop(LiveAudio *a)
{
	if (!a) return;
	atomic_store(&a->stopping, true);
	atomic_store(&a->reading, false);
}
void liveAudioClose(LiveAudio *a)
{
	if (!a) return;
  portENTER_CRITICAL(&audioLock);
  if (activeAudio == a) activeAudio = NULL;
  portEXIT_CRITICAL(&audioLock);
	liveAudioStop(a);
	if (a->capture) esp_capture_close(a->capture);
	if (a->player) av_render_close(a->player);
	if (a->render) audio_render_free_handle(a->render);
	while (a->taskStarted && !atomic_load(&a->done)) vTaskDelay(pdMS_TO_TICKS(10));
	if (a->rxEnabled) i2s_channel_disable(a->rx);
	if (a->txEnabled) i2s_channel_disable(a->tx);
	if (a->rx) i2s_del_channel(a->rx);
	if (a->tx) i2s_del_channel(a->tx);
	if (a->input) audioStreamDelete(a->input);
	if (a->output) audioStreamDelete(a->output);
	free(a->buffers);
	free(a);
	atomic_flag_clear(&streamBuffersOwned);
}
void liveAudioMute(LiveAudio *a, bool mute) {
  if (a) {
    portENTER_CRITICAL(&audioLock);
    atomic_store(&a->muted, mute);
    if (mute) atomic_store(&a->inputReadySinceMs, 0);
    portEXIT_CRITICAL(&audioLock);
  }
  if (atomic_exchange(&quiesceAudio, false)) liveAudioStop(a);
}
void xs_live_audio_quiesce(xsMachine *the) {
  // The peer task owns the audio pointer and applies this on its next update.
  atomic_store(&quiesceAudio, true);
}
void liveAudioVolume(LiveAudio *a, unsigned volume) { if (a) atomic_store(&a->volume, volume); }
int liveAudioError(LiveAudio *a) { return a ? atomic_load(&a->error) : 0; }
const char *liveAudioStage(LiveAudio *a) { return a ? a->stage : "audio_allocate"; }
void liveAudioStats(LiveAudio *a, LiveAudioStats *s)
{
	if (!a) return;
	*s = (LiveAudioStats){atomic_load(&a->captured), atomic_load(&a->rendered), atomic_load(&a->underruns),
		atomic_load(&a->overruns), atomic_load(&a->micLevel), atomic_load(&a->cleanLevel), atomic_load(&a->referenceLevel), atomic_load(&a->outputIdleMs), atomic_load(&a->silenceMs), atomic_load(&a->maxSilenceMs), atomic_load(&a->sourceSamples), atomic_load(&a->requestedRate), atomic_load(&a->requestedChannels), atomic_load(&a->sourceFrameBytes)};
	s->audibleMs = atomic_load(&a->audibleMs);
}

void xs_io_audio_levels(xsMachine *the) {
  unsigned level = 0, idle = 10000, mic = 0, clean = 0, readySince = 0;
  portENTER_CRITICAL(&audioLock);
  if (activeAudio) {
    level = atomic_load(&activeAudio->referenceLevel);
    mic = atomic_load(&activeAudio->micLevel);
    clean = atomic_load(&activeAudio->cleanLevel);
    idle = atomic_load(&activeAudio->outputIdleMs);
    if (idle >= PLAYBACK_IDLE_MS && atomic_load(&activeAudio->reading) &&
        !atomic_load(&activeAudio->muted) && !atomic_load(&activeAudio->stopping) &&
        !atomic_load(&activeAudio->error))
      readySince = atomic_load(&activeAudio->inputReadySinceMs);
  }
  portEXIT_CRITICAL(&audioLock);
  xsmcVars(1);
  if (xsmcArgc && xsmcTypeOf(xsArg(0)) == xsReferenceType)
    xsResult = xsArg(0);
  else
    xsmcSetNewObject(xsResult);
  xsmcSetInteger(xsVar(0), readySince ? (int)((unsigned)(esp_timer_get_time() / 1000) - readySince) : -1);
  xsmcSet(xsResult,xsID("inputReadyMs"),xsVar(0));
  xsmcSetInteger(xsVar(0),level); xsmcSet(xsResult,xsID("referenceLevel"),xsVar(0));
  xsmcSetInteger(xsVar(0),idle); xsmcSet(xsResult,xsID("outputIdleMs"),xsVar(0));
  xsmcSetInteger(xsVar(0),mic); xsmcSet(xsResult,xsID("micLevel"),xsVar(0));
  xsmcSetInteger(xsVar(0),clean); xsmcSet(xsResult,xsID("cleanLevel"),xsVar(0));
}
