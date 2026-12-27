#pragma once
#include "muse_voice_call_core.h"
#include <string.h>

// One owner on the XS task. PCM never crosses into an SDK I2S driver.
#define MIC_FRAMES (6 * MUSE_VC_MIC_RATE)
#define REPLY_FRAMES (4 * MUSE_VC_MIC_RATE)
#define DECODE_BYTES (MUSE_VC_LINE_MAX / 4 * 3)
typedef struct {
    int16_t samples[REPLY_FRAMES];
    size_t head, count;
} MuseReply;

typedef struct {
    muse_vc_call_t call;
    muse_vc_turns_t turns;
    muse_vc_reply_gate_t gate;
    muse_vc_lines_t lines;
    muse_vc_uplink_t up;
    muse_vc_resampler_t down;
    char line[MUSE_VC_LINE_MAX], append[MUSE_VC_APPEND_MAX];
    uint8_t scratch[DECODE_BYTES];
    int16_t decoded[DECODE_BYTES / 3 + 2], mic[MIC_FRAMES];
    MuseReply reply, waiting;
    size_t head, count;
    int64_t now, next, last_audio;
    uint32_t actions;
    bool talking, reply_done, overflow;
} MusePtt;

static void ptt_press(MusePtt *p) {
    p->talking = true;
    p->reply_done = false;
    p->reply.count = p->waiting.count = 0;
    p->count = 0;
    muse_vc_uplink_discard(&p->up);
    muse_vc_reply_gate_press(&p->gate);
    muse_vc_reply_gate_take_flush(&p->gate);
    muse_vc_resampler_init(&p->down, MUSE_VC_WIRE_RATE, MUSE_VC_MIC_RATE);
}

static void ptt_init(MusePtt *p) {
    static const muse_vc_limits_t limits = {
        .open_us = 30000000, .ready_us = 40000000, .idle_us = 45000000,
        .max_us = 900000000, .end_call_us = 3000000, .drain_us = 2000000,
    };
    memset(p, 0, sizeof(*p));
    muse_vc_call_init(&p->call, &limits, &p->turns);
    muse_vc_lines_init(&p->lines, p->line, sizeof(p->line));
    muse_vc_uplink_init(&p->up);
    muse_vc_reply_gate_init(&p->gate);
    ptt_press(p);
}

static bool ptt_capture(MusePtt *p, const void *bytes, size_t size) {
    if (!p->talking || p->call.held) return true;
    size_t n = size / 2;
    if (size % 2 || n > MIC_FRAMES - p->count) return false;
    size_t pos = (p->head + p->count) % MIC_FRAMES;
    size_t first = n < MIC_FRAMES - pos ? n : MIC_FRAMES - pos;
    memcpy(p->mic + pos, bytes, first * 2);
    memcpy(p->mic, (const uint8_t *)bytes + first * 2, (n - first) * 2);
    p->count += n;
    return true;
}

// Pace silence after release so the VM can close this turn without hanging up.
static size_t ptt_send(MusePtt *p, int64_t now) {
    static const int16_t quiet[320];
    if (p->call.state != MUSE_VC_LIVE || now < p->next ||
        !muse_vc_uplink_may_send(&p->up, now, p->call.live_us)) return 0;
    size_t len = 0;
    while (!len) {
        if (p->count) {
            size_t n = MIC_FRAMES - p->head;
            if (n > p->count) n = p->count;
            size_t used = muse_vc_uplink_push(&p->up, p->mic + p->head, n, p->append, &len);
            p->head = (p->head + used) % MIC_FRAMES;
            p->count -= used;
            muse_vc_call_activity(&p->call, now);
        } else if (!p->talking || p->call.held) {
            muse_vc_uplink_push(&p->up, quiet, 320, p->append, &len);
        } else return 0;
    }
    p->next = now + (p->count > 1280 ? 20000 : 40000);
    return len;
}

static void ptt_queue(MusePtt *p, MuseReply *q, const int16_t *samples, size_t n) {
    if (n > REPLY_FRAMES - q->count) {
        p->overflow = true;
        return;
    }
    size_t pos = (q->head + q->count) % REPLY_FRAMES;
    size_t first = n < REPLY_FRAMES - pos ? n : REPLY_FRAMES - pos;
    memcpy(q->samples + pos, samples, first * 2);
    memcpy(q->samples, samples + first, (n - first) * 2);
    q->count += n;
}

// reply_done is a protocol event. Only the Host sink can report actual drain.
static size_t ptt_read(MusePtt *p, int16_t *out, size_t capacity) {
    MuseReply *q = &p->reply;
    if (p->talking || p->overflow || p->call.state != MUSE_VC_LIVE) return 0;
    size_t n = capacity < q->count ? capacity : q->count;
    size_t first = n < REPLY_FRAMES - q->head ? n : REPLY_FRAMES - q->head;
    memcpy(out, q->samples + q->head, first * 2);
    memcpy(out + first, q->samples, (n - first) * 2);
    q->head = (q->head + n) % REPLY_FRAMES;
    q->count -= n;
    return n;
}

static void ptt_line(void *context, const char *line, size_t len) {
    MusePtt *p = context;
    muse_vc_event_t e;
    if (p->overflow || !muse_vc_parse_event(line, len, &e)) return;
    uint32_t actions = muse_vc_call_event(&p->call, &e, p->now);
    p->actions |= actions;
    if (actions & MUSE_VC_ACT_FLUSH) {
        p->reply.count = p->waiting.count = 0;
        p->reply_done = false;
    }
    if (e.kind == MUSE_VC_EV_AUDIO && !e.audio_rate_ok) return;
    if (p->call.state != MUSE_VC_LIVE) return;
    if (p->call.held) {
        p->count = 0;
        muse_vc_uplink_discard(&p->up);
    }
    bool waiting = muse_vc_reply_gate_waiting(&p->gate);
    muse_vc_gate_verdict_t verdict = MUSE_VC_GATE_DROP;
    if (e.kind == MUSE_VC_EV_AUDIO) verdict = muse_vc_reply_gate_audio(&p->gate, &e);
    else muse_vc_reply_gate_event(&p->gate, &e);
    uint8_t flush = muse_vc_reply_gate_take_flush(&p->gate);
    if (flush & MUSE_VC_GATE_FLUSH_PLAYING) {
        p->reply.count = 0;
        p->actions |= MUSE_VC_ACT_FLUSH;
    }
    if (flush & MUSE_VC_GATE_FLUSH_WAITING) p->waiting.count = 0;
    if (muse_vc_reply_gate_full(&p->gate)) p->overflow = true;
    if (waiting && !muse_vc_reply_gate_waiting(&p->gate)) {
        if (e.kind == MUSE_VC_EV_TURN_STARTED && muse_vc_reply_gate_captions(&p->gate))
            ptt_queue(p, &p->reply, p->waiting.samples, p->waiting.count);
        p->waiting.count = 0;
    }
    if (muse_vc_reply_gate_done(&p->gate, &e) || muse_vc_reply_gate_take_dropped(&p->gate))
        p->reply_done = true;
    if (verdict == MUSE_VC_GATE_DROP) return;
    bool audible;
    long n = muse_vc_decode_audio(&p->down, e.audio, p->scratch, sizeof(p->scratch), p->decoded, &audible);
    if (n > 0) {
        p->last_audio = p->now;
        ptt_queue(p, verdict == MUSE_VC_GATE_HOLD ? &p->waiting : &p->reply, p->decoded, n);
    }
}


// Feed WebSocket body fragments without assuming that they end on a line.
static uint32_t ptt_feed(MusePtt *p, const uint8_t *bytes, size_t size, int64_t now) {
    p->now = now;
    p->actions = 0;
    muse_vc_lines_feed(&p->lines, bytes, size, ptt_line, p, NULL);
    if (p->overflow || p->lines.skipped)
        p->actions |= muse_vc_call_hang_up(&p->call, MUSE_VC_END_FAILED, now);
    return p->actions;
}
