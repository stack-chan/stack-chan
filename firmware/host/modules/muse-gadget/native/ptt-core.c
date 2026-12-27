#include "xsmc.h"
#include "xsHost.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "ptt.h"
#include "muse-transport.h"
#include <sys/time.h>

void xs_muse_ptt_destructor(void *data) { free(data); }

static MusePtt *getPtt(xsMachine *the) {
    MusePtt *p = xsmcGetHostData(xsThis);
    if (!p) xsUnknownError("Muse call closed");
    return p;
}

void xs_muse_ptt_open(xsMachine *the) {
    MusePtt *p = heap_caps_malloc(sizeof(*p), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!p) xsUnknownError("Muse voice allocation failed");
    ptt_init(p);
    xsmcSetHostData(xsThis, p);
}

void xs_muse_ptt_close(xsMachine *the) {
    void *data = xsmcGetHostData(xsThis);
    xsmcSetHostData(xsThis, NULL);
    free(data);
}

void xs_muse_ptt_begin(xsMachine *the) {
    MusePtt *p = getPtt(the);
    char id[MUSE_VC_CALL_ID_MAX], device[MUSE_VC_ID_MAX];
    char body[MUSE_VC_ADMISSION_MAX + sizeof(MUSE_VC_CAPABILITY_OFFER)];
    xsmcToStringBuffer(xsArg(0), id, sizeof(id));
    xsmcToStringBuffer(xsArg(1), device, sizeof(device));
    if (!muse_vc_admission(id, device, false, true, body, MUSE_VC_ADMISSION_MAX))
        xsUnknownError("Invalid Muse admission");
    strcat(body, MUSE_VC_CAPABILITY_OFFER);
    muse_vc_call_begin(&p->call, id, esp_timer_get_time());
    xsmcSetArrayBuffer(xsResult, body, strlen(body));
}

void xs_muse_ptt_talk(xsMachine *the) {
    MusePtt *p = getPtt(the);
    if (xsmcToBoolean(xsArg(0))) ptt_press(p);
    else p->talking = false;
}

void xs_muse_ptt_capture(xsMachine *the) {
    MusePtt *p = getPtt(the);
    void *data;
    xsUnsignedValue size;
    xsmcGetBufferReadable(xsArg(0), &data, &size);
    if (!ptt_capture(p, data, size)) xsUnknownError("Muse input overrun");
}

void xs_muse_ptt_send(xsMachine *the) {
    MusePtt *p = getPtt(the);
    size_t n = ptt_send(p, esp_timer_get_time());
    if (n) muse_transport_send_voice(the, xsArg(0), p->append, n);
}

void xs_muse_ptt_read(xsMachine *the) {
    MusePtt *p = getPtt(the);
    void *buffer;
    xsUnsignedValue size;
    xsmcGetBufferWritable(xsArg(0), &buffer, &size);
    // Coalesce three 40 ms frames before crossing the XS media pipeline.
    // Drain short tails even if the remote completion event is late.
    if (p->reply.count && !p->reply_done && p->reply.count < 1920 &&
        esp_timer_get_time() - p->last_audio < 90000) return;
    size_t n = ptt_read(p, buffer, size / 2);
    if (n) xsmcSetInteger(xsResult, n * 2);
    else if (p->reply_done && !p->talking && !p->reply.count) {
        p->reply_done = false;
        xsmcSetNull(xsResult);
    }
}

void muse_ptt_receive(xsMachine *the, xsSlot slot, int status, const uint8_t *data, size_t size,
                      bool end, bool reset) {
    MusePtt *p = xsmcGetHostDataValidate(slot, xs_muse_ptt_destructor);
    if (!p) xsUnknownError("Muse call closed");
    int64_t now = esp_timer_get_time();
    uint32_t actions = status ? muse_vc_call_head(&p->call, status, now) : 0;
    if (size && !reset) actions |= ptt_feed(p, data, size, now);
    if (reset || end) actions |= muse_vc_call_media_end(&p->call, !reset, status, now);
    xsmcSetInteger(xsResult, actions);
}

void xs_muse_ptt_poll(xsMachine *the) {
    MusePtt *p = getPtt(the);
    xsmcSetInteger(xsResult, muse_vc_call_poll(&p->call, esp_timer_get_time()));
}

void xs_muse_ptt_hangup(xsMachine *the) {
    MusePtt *p = getPtt(the);
    xsmcSetInteger(xsResult, muse_vc_call_hang_up(&p->call, MUSE_VC_END_LOCAL, esp_timer_get_time()));
}

void xs_muse_ptt_end_body(xsMachine *the) {
    MusePtt *p = getPtt(the);
    char body[MUSE_VC_END_CALL_MAX];
    struct timeval tv;
    gettimeofday(&tv, NULL);
    int64_t now = esp_timer_get_time();
    if (!muse_vc_end_call_body(&p->call, (int64_t)tv.tv_sec * 1000 + tv.tv_usec / 1000, now, body, sizeof(body)))
        xsUnknownError("Muse end-call unavailable");
    muse_vc_call_end_call_sent(&p->call, now);
    xsmcSetArrayBuffer(xsResult, body, strlen(body));
}

void xs_muse_ptt_ack(xsMachine *the) {
    MusePtt *p = getPtt(the);
    xsmcSetInteger(xsResult, muse_vc_call_end_call_done(&p->call, esp_timer_get_time()));
}
