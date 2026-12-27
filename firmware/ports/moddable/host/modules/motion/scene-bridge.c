#include "xs.h"
#include "xsmc.h"
#include "scene.h"
#include <string.h>

static void* scene_buffer(xsMachine* the, int arg_index, size_t expected, const char* label) {
    void* bytes;
    xsUnsignedValue size;
    xsmcGetBufferWritable(xsArg(arg_index), &bytes, &size);
    if (size != expected)
        xsRangeError("%s", label);
    return bytes;
}

void xs_sc_scene_engine_size(xsMachine* the) {
    xsResult = xsInteger((xsIntegerValue)sizeof(struct sc_scene_engine));
}

void xs_sc_scene_desc_size(xsMachine* the) {
    xsResult = xsInteger((xsIntegerValue)sizeof(struct sc_scene_desc));
}

void xs_sc_scene_step_out_size(xsMachine* the) {
    xsResult = xsInteger((xsIntegerValue)sizeof(struct sc_scene_step_out));
}

void xs_sc_scene_init(xsMachine* the) {
    struct sc_scene_engine* eng =
        (struct sc_scene_engine*)scene_buffer(the, 0, sizeof(struct sc_scene_engine), "scene engine");
    sc_scene_init(eng);
}

void xs_sc_scene_reset(xsMachine* the) {
    struct sc_scene_engine* eng =
        (struct sc_scene_engine*)scene_buffer(the, 0, sizeof(struct sc_scene_engine), "scene engine");
    sc_scene_reset(eng);
}

void xs_sc_scene_desc_init(xsMachine* the) {
    uint32_t owner_id = (uint32_t)xsmcToUnsigned(xsArg(1));
    uint32_t resource_mask = (uint32_t)xsmcToUnsigned(xsArg(2));
    uint32_t duration_ms = (uint32_t)xsmcToUnsigned(xsArg(3));
    uint8_t lane = (uint8_t)xsmcToInteger(xsArg(4));
    uint8_t policy = (uint8_t)xsmcToInteger(xsArg(5));
    uint8_t loop = (uint8_t)xsmcToInteger(xsArg(6));
    struct sc_scene_desc* desc =
        (struct sc_scene_desc*)scene_buffer(the, 0, sizeof(struct sc_scene_desc), "scene desc");

    memset(desc, 0, sizeof(*desc));
    desc->owner_id = owner_id;
    desc->resource_mask = resource_mask;
    desc->duration_ms = duration_ms;
    desc->lane = lane;
    desc->policy = policy;
    desc->loop = loop;
}

void xs_sc_scene_desc_add_segment(xsMachine* the) {
    uint16_t track_id = (uint16_t)xsmcToUnsigned(xsArg(1));
    uint32_t offset_ms = (uint32_t)xsmcToUnsigned(xsArg(2));
    uint32_t duration_ms = (uint32_t)xsmcToUnsigned(xsArg(3));
    uint8_t mode = (uint8_t)xsmcToInteger(xsArg(4));
    uint8_t curve = (uint8_t)xsmcToInteger(xsArg(5));
    float value = (float)xsmcToNumber(xsArg(6));
    struct sc_scene_desc* desc =
        (struct sc_scene_desc*)scene_buffer(the, 0, sizeof(struct sc_scene_desc), "scene desc");

    if (desc->segment_count >= SC_SCENE_MAX_SEGMENTS) {
        xsResult = xsInteger(0);
        return;
    }
    {
        struct sc_track_segment* seg = &desc->segments[desc->segment_count++];
        seg->track_id = track_id;
        seg->offset_ms = offset_ms;
        seg->duration_ms = duration_ms;
        seg->mode = mode;
        seg->curve = curve;
        seg->value = value;
    }
    xsResult = xsInteger(1);
}

void xs_sc_scene_desc_add_event(xsMachine* the) {
    uint32_t offset_ms = (uint32_t)xsmcToUnsigned(xsArg(1));
    uint16_t kind = (uint16_t)xsmcToUnsigned(xsArg(2));
    int32_t payload = (int32_t)xsmcToInteger(xsArg(3));
    struct sc_scene_desc* desc =
        (struct sc_scene_desc*)scene_buffer(the, 0, sizeof(struct sc_scene_desc), "scene desc");

    if (desc->event_count >= SC_SCENE_MAX_EVENTS) {
        xsResult = xsInteger(0);
        return;
    }
    {
        struct sc_scene_event* ev = &desc->events[desc->event_count++];
        ev->offset_ms = offset_ms;
        ev->kind = kind;
        ev->payload = payload;
    }
    xsResult = xsInteger(1);
}

void xs_sc_scene_desc_add_light_step(xsMachine* the) {
    uint32_t offset_ms = (uint32_t)xsmcToUnsigned(xsArg(1));
    uint32_t duration_ms = (uint32_t)xsmcToUnsigned(xsArg(2));
    uint32_t period_ms = (uint32_t)xsmcToUnsigned(xsArg(3));
    uint8_t pattern = (uint8_t)xsmcToInteger(xsArg(4));
    uint8_t curve = (uint8_t)xsmcToInteger(xsArg(5));
    uint8_t hue_mode = (uint8_t)xsmcToInteger(xsArg(6));
    float hue_deg = (float)xsmcToNumber(xsArg(7));
    float sat = (float)xsmcToNumber(xsArg(8));
    float val = (float)xsmcToNumber(xsArg(9));
    struct sc_scene_desc* desc =
        (struct sc_scene_desc*)scene_buffer(the, 0, sizeof(struct sc_scene_desc), "scene desc");

    if (desc->light_step_count >= SC_SCENE_MAX_LIGHT_STEPS) {
        xsResult = xsInteger(0);
        return;
    }
    {
        struct sc_light_step* step = &desc->light_steps[desc->light_step_count++];
        step->offset_ms = offset_ms;
        step->duration_ms = duration_ms;
        step->period_ms = period_ms;
        step->pattern = pattern;
        step->curve = curve;
        step->hue_mode = hue_mode;
        step->hue_deg = hue_deg;
        step->sat = sat;
        step->val = val;
    }
    xsResult = xsInteger(1);
}

void xs_sc_scene_start(xsMachine* the) {
    int64_t now_ms = (int64_t)xsmcToNumber(xsArg(2));
    struct sc_scene_engine* eng =
        (struct sc_scene_engine*)scene_buffer(the, 0, sizeof(struct sc_scene_engine), "scene engine");
    const struct sc_scene_desc* desc =
        (const struct sc_scene_desc*)scene_buffer(the, 1, sizeof(struct sc_scene_desc), "scene desc");
    uint32_t id = sc_scene_start(eng, desc, now_ms);
    xsResult = xsNumber((xsNumberValue)id);
}

void xs_sc_scene_cancel(xsMachine* the) {
    uint32_t scene_id = (uint32_t)xsmcToUnsigned(xsArg(1));
    struct sc_scene_engine* eng =
        (struct sc_scene_engine*)scene_buffer(the, 0, sizeof(struct sc_scene_engine), "scene engine");
    xsResult = xsInteger(sc_scene_cancel(eng, scene_id));
}

void xs_sc_scene_cancel_owner(xsMachine* the) {
    uint32_t owner_id = (uint32_t)xsmcToUnsigned(xsArg(1));
    struct sc_scene_engine* eng =
        (struct sc_scene_engine*)scene_buffer(the, 0, sizeof(struct sc_scene_engine), "scene engine");
    xsResult = xsInteger((xsIntegerValue)sc_scene_cancel_owner(eng, owner_id));
}

void xs_sc_scene_step(xsMachine* the) {
    int64_t now_ms = (int64_t)xsmcToNumber(xsArg(2));
    struct sc_scene_engine* eng =
        (struct sc_scene_engine*)scene_buffer(the, 0, sizeof(struct sc_scene_engine), "scene engine");
    struct sc_scene_step_out* out =
        (struct sc_scene_step_out*)scene_buffer(the, 1, sizeof(struct sc_scene_step_out), "scene step out");
    sc_scene_step(eng, now_ms, out);
    xsResult = xsInteger((xsIntegerValue)out->next_delay_ms);
}

void xs_sc_scene_out_active_resources(xsMachine* the) {
    const struct sc_scene_step_out* out =
        (const struct sc_scene_step_out*)scene_buffer(the, 0, sizeof(struct sc_scene_step_out), "scene step out");
    xsResult = xsInteger((xsIntegerValue)out->active_resources);
}

void xs_sc_scene_out_exclusive_active(xsMachine* the) {
    const struct sc_scene_step_out* out =
        (const struct sc_scene_step_out*)scene_buffer(the, 0, sizeof(struct sc_scene_step_out), "scene step out");
    xsResult = xsInteger((xsIntegerValue)out->exclusive_active);
}

void xs_sc_scene_out_cmd_count(xsMachine* the) {
    const struct sc_scene_step_out* out =
        (const struct sc_scene_step_out*)scene_buffer(the, 0, sizeof(struct sc_scene_step_out), "scene step out");
    xsResult = xsInteger((xsIntegerValue)out->cmd_count);
}

void xs_sc_scene_out_event_count(xsMachine* the) {
    const struct sc_scene_step_out* out =
        (const struct sc_scene_step_out*)scene_buffer(the, 0, sizeof(struct sc_scene_step_out), "scene step out");
    xsResult = xsInteger((xsIntegerValue)out->event_count);
}

void xs_sc_scene_out_sample_active(xsMachine* the) {
    int tid = xsmcToInteger(xsArg(1));
    const struct sc_scene_step_out* out =
        (const struct sc_scene_step_out*)scene_buffer(the, 0, sizeof(struct sc_scene_step_out), "scene step out");
    if (tid < 0 || tid >= SC_SCENE_MAX_TRACKS)
        xsRangeError("track_id");
    xsResult = xsInteger((xsIntegerValue)out->samples[tid].active);
}

void xs_sc_scene_out_sample_mode(xsMachine* the) {
    int tid = xsmcToInteger(xsArg(1));
    const struct sc_scene_step_out* out =
        (const struct sc_scene_step_out*)scene_buffer(the, 0, sizeof(struct sc_scene_step_out), "scene step out");
    if (tid < 0 || tid >= SC_SCENE_MAX_TRACKS)
        xsRangeError("track_id");
    xsResult = xsInteger((xsIntegerValue)out->samples[tid].mode);
}

void xs_sc_scene_out_sample_scene_id(xsMachine* the) {
    int tid = xsmcToInteger(xsArg(1));
    const struct sc_scene_step_out* out =
        (const struct sc_scene_step_out*)scene_buffer(the, 0, sizeof(struct sc_scene_step_out), "scene step out");
    if (tid < 0 || tid >= SC_SCENE_MAX_TRACKS)
        xsRangeError("track_id");
    xsResult = xsNumber((xsNumberValue)out->samples[tid].scene_id);
}

void xs_sc_scene_out_sample_value(xsMachine* the) {
    int tid = xsmcToInteger(xsArg(1));
    const struct sc_scene_step_out* out =
        (const struct sc_scene_step_out*)scene_buffer(the, 0, sizeof(struct sc_scene_step_out), "scene step out");
    if (tid < 0 || tid >= SC_SCENE_MAX_TRACKS)
        xsRangeError("track_id");
    xsResult = xsNumber((xsNumberValue)out->samples[tid].value);
}

void xs_sc_scene_out_cmd_track_id(xsMachine* the) {
    int idx = xsmcToInteger(xsArg(1));
    const struct sc_scene_step_out* out =
        (const struct sc_scene_step_out*)scene_buffer(the, 0, sizeof(struct sc_scene_step_out), "scene step out");
    if (idx < 0 || idx >= (int)out->cmd_count)
        xsRangeError("cmd idx");
    xsResult = xsInteger((xsIntegerValue)out->cmds[idx].track_id);
}

void xs_sc_scene_out_cmd_mode(xsMachine* the) {
    int idx = xsmcToInteger(xsArg(1));
    const struct sc_scene_step_out* out =
        (const struct sc_scene_step_out*)scene_buffer(the, 0, sizeof(struct sc_scene_step_out), "scene step out");
    if (idx < 0 || idx >= (int)out->cmd_count)
        xsRangeError("cmd idx");
    xsResult = xsInteger((xsIntegerValue)out->cmds[idx].mode);
}

void xs_sc_scene_out_cmd_curve(xsMachine* the) {
    int idx = xsmcToInteger(xsArg(1));
    const struct sc_scene_step_out* out =
        (const struct sc_scene_step_out*)scene_buffer(the, 0, sizeof(struct sc_scene_step_out), "scene step out");
    if (idx < 0 || idx >= (int)out->cmd_count)
        xsRangeError("cmd idx");
    xsResult = xsInteger((xsIntegerValue)out->cmds[idx].curve);
}

void xs_sc_scene_out_cmd_scene_id(xsMachine* the) {
    int idx = xsmcToInteger(xsArg(1));
    const struct sc_scene_step_out* out =
        (const struct sc_scene_step_out*)scene_buffer(the, 0, sizeof(struct sc_scene_step_out), "scene step out");
    if (idx < 0 || idx >= (int)out->cmd_count)
        xsRangeError("cmd idx");
    xsResult = xsNumber((xsNumberValue)out->cmds[idx].scene_id);
}

void xs_sc_scene_out_cmd_remaining_ms(xsMachine* the) {
    int idx = xsmcToInteger(xsArg(1));
    const struct sc_scene_step_out* out =
        (const struct sc_scene_step_out*)scene_buffer(the, 0, sizeof(struct sc_scene_step_out), "scene step out");
    if (idx < 0 || idx >= (int)out->cmd_count)
        xsRangeError("cmd idx");
    xsResult = xsInteger((xsIntegerValue)out->cmds[idx].remaining_ms);
}

void xs_sc_scene_out_cmd_value(xsMachine* the) {
    int idx = xsmcToInteger(xsArg(1));
    const struct sc_scene_step_out* out =
        (const struct sc_scene_step_out*)scene_buffer(the, 0, sizeof(struct sc_scene_step_out), "scene step out");
    if (idx < 0 || idx >= (int)out->cmd_count)
        xsRangeError("cmd idx");
    xsResult = xsNumber((xsNumberValue)out->cmds[idx].value);
}

void xs_sc_scene_out_event_scene_id(xsMachine* the) {
    int idx = xsmcToInteger(xsArg(1));
    const struct sc_scene_step_out* out = (const struct sc_scene_step_out*)scene_buffer(
        the, 0, sizeof(struct sc_scene_step_out), "scene step out");
    if (idx < 0 || idx >= (int)out->event_count)
        xsRangeError("event_scene_id idx");
    xsResult = xsNumber((xsNumberValue)out->events[idx].scene_id);
}

void xs_sc_scene_out_event_offset_ms(xsMachine* the) {
    int idx = xsmcToInteger(xsArg(1));
    const struct sc_scene_step_out* out = (const struct sc_scene_step_out*)scene_buffer(
        the, 0, sizeof(struct sc_scene_step_out), "scene step out");
    if (idx < 0 || idx >= (int)out->event_count)
        xsRangeError("event_offset_ms idx");
    xsResult = xsNumber((xsNumberValue)out->events[idx].offset_ms);
}

void xs_sc_scene_out_ended_count(xsMachine* the) {
    const struct sc_scene_step_out* out = (const struct sc_scene_step_out*)scene_buffer(
        the, 0, sizeof(struct sc_scene_step_out), "scene step out");
    xsResult = xsInteger((xsIntegerValue)out->ended_count);
}

void xs_sc_scene_out_ended_scene_id(xsMachine* the) {
    int idx = xsmcToInteger(xsArg(1));
    const struct sc_scene_step_out* out = (const struct sc_scene_step_out*)scene_buffer(
        the, 0, sizeof(struct sc_scene_step_out), "scene step out");
    if (idx < 0 || idx >= (int)out->ended_count)
        xsRangeError("ended_scene_id idx");
    xsResult = xsNumber((xsNumberValue)out->ended[idx].scene_id);
}

void xs_sc_scene_out_ended_reason(xsMachine* the) {
    int idx = xsmcToInteger(xsArg(1));
    const struct sc_scene_step_out* out = (const struct sc_scene_step_out*)scene_buffer(
        the, 0, sizeof(struct sc_scene_step_out), "scene step out");
    if (idx < 0 || idx >= (int)out->ended_count)
        xsRangeError("ended_reason idx");
    xsResult = xsInteger((xsIntegerValue)out->ended[idx].reason);
}

void xs_sc_scene_out_event_kind(xsMachine* the) {
    int idx = xsmcToInteger(xsArg(1));
    const struct sc_scene_step_out* out =
        (const struct sc_scene_step_out*)scene_buffer(the, 0, sizeof(struct sc_scene_step_out), "scene step out");
    if (idx < 0 || idx >= (int)out->event_count)
        xsRangeError("event idx");
    xsResult = xsInteger((xsIntegerValue)out->events[idx].kind);
}

void xs_sc_scene_out_event_payload(xsMachine* the) {
    int idx = xsmcToInteger(xsArg(1));
    const struct sc_scene_step_out* out =
        (const struct sc_scene_step_out*)scene_buffer(the, 0, sizeof(struct sc_scene_step_out), "scene step out");
    if (idx < 0 || idx >= (int)out->event_count)
        xsRangeError("event idx");
    xsResult = xsInteger((xsIntegerValue)out->events[idx].payload);
}

void xs_sc_scene_out_light_active(xsMachine* the) {
    const struct sc_scene_step_out* out =
        (const struct sc_scene_step_out*)scene_buffer(the, 0, sizeof(struct sc_scene_step_out), "scene step out");
    xsResult = xsInteger((xsIntegerValue)out->light.active);
}

void xs_sc_scene_out_light_changed(xsMachine* the) {
    const struct sc_scene_step_out* out =
        (const struct sc_scene_step_out*)scene_buffer(the, 0, sizeof(struct sc_scene_step_out), "scene step out");
    xsResult = xsInteger((xsIntegerValue)out->light.changed);
}

void xs_sc_scene_out_light_pattern(xsMachine* the) {
    const struct sc_scene_step_out* out =
        (const struct sc_scene_step_out*)scene_buffer(the, 0, sizeof(struct sc_scene_step_out), "scene step out");
    xsResult = xsInteger((xsIntegerValue)out->light.pattern);
}

void xs_sc_scene_out_light_scene_id(xsMachine* the) {
    const struct sc_scene_step_out* out =
        (const struct sc_scene_step_out*)scene_buffer(the, 0, sizeof(struct sc_scene_step_out), "scene step out");
    xsResult = xsNumber((xsNumberValue)out->light.scene_id);
}

void xs_sc_scene_out_light_r(xsMachine* the) {
    const struct sc_scene_step_out* out =
        (const struct sc_scene_step_out*)scene_buffer(the, 0, sizeof(struct sc_scene_step_out), "scene step out");
    xsResult = xsInteger((xsIntegerValue)out->light.r);
}

void xs_sc_scene_out_light_g(xsMachine* the) {
    const struct sc_scene_step_out* out =
        (const struct sc_scene_step_out*)scene_buffer(the, 0, sizeof(struct sc_scene_step_out), "scene step out");
    xsResult = xsInteger((xsIntegerValue)out->light.g);
}

void xs_sc_scene_out_light_b(xsMachine* the) {
    const struct sc_scene_step_out* out =
        (const struct sc_scene_step_out*)scene_buffer(the, 0, sizeof(struct sc_scene_step_out), "scene step out");
    xsResult = xsInteger((xsIntegerValue)out->light.b);
}

void xs_sc_scene_out_light_hue(xsMachine* the) {
    const struct sc_scene_step_out* out =
        (const struct sc_scene_step_out*)scene_buffer(the, 0, sizeof(struct sc_scene_step_out), "scene step out");
    xsResult = xsNumber((xsNumberValue)out->light.hue_deg);
}
