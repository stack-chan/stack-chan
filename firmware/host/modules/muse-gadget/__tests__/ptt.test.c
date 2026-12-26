#include "../native/ptt.h"
#include <assert.h>

static MusePtt p;
static void event(const char *json) {
    ptt_feed(&p, (const uint8_t *)json, strlen(json), ++p.now);
    ptt_feed(&p, (const uint8_t *)"\n", 1, ++p.now);
}

int main(void) {
    int16_t pcm[640] = {1};
    ptt_init(&p);
    muse_vc_call_begin(&p.call, "call", 1);
    assert(ptt_capture(&p, pcm, sizeof(pcm)));
    assert(!ptt_send(&p, 2));
    assert(!muse_vc_call_head(&p.call, 200, 3));
    p.now = 4;
    event("{\"type\":\"hatch.voice.session\",\"call_id\":\"call\",\"session_id\":\"s\"}");
    assert(p.actions & MUSE_VC_ACT_READY);
    assert(ptt_send(&p, 10));
    p.talking = false;
    assert(ptt_send(&p, 40010));
    event("{\"type\":\"input_audio_buffer.speech_started\",\"item_id\":\"i\"}");
    event("{\"type\":\"hatch.voice.turn_started\",\"submission_message_id\":\"t\",\"item_id\":\"i\"}");
    event("{\"type\":\"response.created\",\"response\":{\"id\":\"r\"}}");
    const char *audio = "{\"type\":\"continuous_audio_video.delta\",\"response_id\":\"r\","
                        "\"audio_delta\":{\"audio_frames\":\"AQACAAMA\"}}";
    event(audio);
    event("{\"type\":\"response.done\",\"response\":{\"id\":\"r\"}}");
    assert(p.reply_done && p.reply.count);
    assert(ptt_read(&p, pcm, 1) == 1);
    event(audio);
    assert(p.reply.count);
    ptt_press(&p);
    p.talking = false;
    event(audio);
    assert(!ptt_read(&p, pcm, 640));
    assert(!p.reply_done);
    ptt_press(&p);
    for (int i = 0; i < MIC_FRAMES / 640; ++i) assert(ptt_capture(&p, pcm, sizeof(pcm)));
    assert(!ptt_capture(&p, pcm, sizeof(pcm)));
    assert(muse_vc_call_hang_up(&p.call, MUSE_VC_END_LOCAL, 50000) & MUSE_VC_ACT_END_CALL);
    assert(p.call.state == MUSE_VC_ENDING);
    assert(!ptt_send(&p, 50001));
    muse_vc_call_end_call_sent(&p.call, 50001);
    assert(muse_vc_call_end_call_done(&p.call, 50002) & MUSE_VC_ACT_HALF_CLOSE);
    assert(muse_vc_call_media_end(&p.call, true, 200, 50003) & MUSE_VC_ACT_ENDED);

    ptt_init(&p);
    muse_vc_call_begin(&p.call, "redial", 1);
    assert(muse_vc_call_lost(&p.call, 2) & MUSE_VC_ACT_ENDED);
    assert(p.call.reason == MUSE_VC_END_LOST);
    ptt_init(&p);
    muse_vc_call_begin(&p.call, "reject", 1);
    muse_vc_call_head(&p.call, 403, 2);
    assert(p.call.reason == MUSE_VC_END_REJECTED);
}
