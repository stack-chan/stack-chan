#include "scene.h"
#include "../include/stackchan/c_zero.h"
#include <math.h>

static const float SC_PI = 3.14159265358979323846f;
static const float SC_TWO_PI = 6.28318530717958647692f;

static float sc_wrap_pi(float angle) {
    float r = fmodf(angle + SC_PI, SC_TWO_PI);
    if (r < 0.0f)
        r += SC_TWO_PI;
    return r - SC_PI;
}

static float sc_clamp01(float x) {
    if (x < 0.0f)
        return 0.0f;
    if (x > 1.0f)
        return 1.0f;
    return x;
}

static float sc_wrap_deg360(float deg) {
    float r = fmodf(deg, 360.0f);
    if (r < 0.0f)
        r += 360.0f;
    if (r >= 360.0f || r == 0.0f)
        r = 0.0f;
    return r;
}

static float sc_shortest_hue_delta(float from_deg, float to_deg) {
    float d = fmodf(to_deg - from_deg, 360.0f);
    if (d > 180.0f)
        d -= 360.0f;
    else if (d < -180.0f)
        d += 360.0f;
    return d;
}

void sc_hsv_to_rgb(float hue_deg, float sat, float val, uint8_t* r, uint8_t* g, uint8_t* b) {
    float h = isfinite(hue_deg) ? sc_wrap_deg360(hue_deg) : 0.0f;
    float s = isfinite(sat) ? sc_clamp01(sat) : 0.0f;
    float v = isfinite(val) ? sc_clamp01(val) : 0.0f;
    float c = v * s;
    float sector = h / 60.0f;
    float x = c * (1.0f - fabsf(fmodf(sector, 2.0f) - 1.0f));
    float m = v - c;
    float rf = 0.0f;
    float gf = 0.0f;
    float bf = 0.0f;

    if (sector < 1.0f) {
        rf = c;
        gf = x;
    } else if (sector < 2.0f) {
        rf = x;
        gf = c;
    } else if (sector < 3.0f) {
        gf = c;
        bf = x;
    } else if (sector < 4.0f) {
        gf = x;
        bf = c;
    } else if (sector < 5.0f) {
        rf = x;
        bf = c;
    } else {
        rf = c;
        bf = x;
    }

    if (r)
        *r = (uint8_t)(sc_clamp01(rf + m) * 255.0f + 0.5f);
    if (g)
        *g = (uint8_t)(sc_clamp01(gf + m) * 255.0f + 0.5f);
    if (b)
        *b = (uint8_t)(sc_clamp01(bf + m) * 255.0f + 0.5f);
}

static float sc_eval_curve(uint8_t curve, float u) {
    if (u <= 0.0f)
        return (curve == SC_CURVE_STEP) ? 1.0f : 0.0f;
    if (u >= 1.0f)
        return 1.0f;

    switch (curve) {
    case SC_CURVE_STEP:
        return 1.0f;
    case SC_CURVE_LINEAR:
    case SC_CURVE_NATIVE:
        return u;
    case SC_CURVE_QUAD_OUT: {
        float inv = 1.0f - u;
        return 1.0f - inv * inv;
    }
    case SC_CURVE_COSINE_IN_OUT:
        return 0.5f * (1.0f - cosf(SC_PI * u));
    default:
        return u;
    }
}

static int sc_validate_desc(const struct sc_scene_desc* desc, uint32_t* out_track_mask) {
    uint8_t has_prev[SC_SCENE_MAX_TRACKS] = SC_ZERO_INIT;
    uint8_t prev_inf[SC_SCENE_MAX_TRACKS] = SC_ZERO_INIT;
    uint8_t prev_zero_dur[SC_SCENE_MAX_TRACKS] = SC_ZERO_INIT;
    uint64_t prev_end[SC_SCENE_MAX_TRACKS] = SC_ZERO_INIT;
    uint32_t track_mask = 0u;
    uint8_t i;

    if (!desc)
        return 0;
    if (desc->lane > SC_LANE_EXCLUSIVE)
        return 0;
    if (desc->policy > SC_POLICY_REJECT)
        return 0;
    if (desc->segment_count > SC_SCENE_MAX_SEGMENTS)
        return 0;
    if (desc->event_count > SC_SCENE_MAX_EVENTS)
        return 0;
    if (desc->light_step_count > SC_SCENE_MAX_LIGHT_STEPS)
        return 0;
    if (desc->loop && desc->duration_ms == 0u)
        return 0;

    for (i = 0u; i < desc->segment_count; ++i) {
        const struct sc_track_segment* seg = &desc->segments[i];
        uint16_t tid = seg->track_id;
        uint64_t start;
        uint64_t end;

        if (tid >= SC_SCENE_MAX_TRACKS)
            return 0;
        if (seg->mode > SC_TRACK_VELOCITY)
            return 0;
        if (seg->curve > SC_CURVE_NATIVE)
            return 0;
        if (!isfinite(seg->value))
            return 0;

        start = (uint64_t)seg->offset_ms;
        end = start + (uint64_t)seg->duration_ms;

        if (has_prev[tid]) {
            if (prev_inf[tid])
                return 0;
            if (start < prev_end[tid])
                return 0;
            if (prev_zero_dur[tid] && start == prev_end[tid])
                return 0;
        }

        has_prev[tid] = 1u;
        prev_inf[tid] = (seg->mode == SC_TRACK_VELOCITY && seg->duration_ms == 0u) ? 1u : 0u;
        prev_zero_dur[tid] = (seg->duration_ms == 0u) ? 1u : 0u;
        prev_end[tid] = end;
        track_mask |= (1u << tid);
    }

    for (i = 0u; i < desc->light_step_count; ++i) {
        const struct sc_light_step* step = &desc->light_steps[i];
        if (step->pattern > SC_LIGHT_FADE)
            return 0;
        if (step->curve > SC_CURVE_NATIVE)
            return 0;
        if (step->hue_mode > SC_HUE_DIRECT)
            return 0;
        if (!isfinite(step->hue_deg) || !isfinite(step->sat) || !isfinite(step->val))
            return 0;
        if (i > 0u && step->offset_ms < desc->light_steps[i - 1u].offset_ms)
            return 0;
        if ((step->pattern == SC_LIGHT_BLINK || step->pattern == SC_LIGHT_BREATH ||
             step->pattern == SC_LIGHT_RAINBOW) &&
            step->period_ms == 0u) {
            return 0;
        }
    }

    if (out_track_mask)
        *out_track_mask = track_mask;
    return 1;
}

int sc_scene_validate(const struct sc_scene_desc* desc) {
    return sc_validate_desc(desc, NULL);
}

static void sc_init_tracks(struct sc_scene_engine* engine) {
    int i;
    for (i = 0; i < SC_SCENE_MAX_TRACKS; ++i) {
        engine->tracks[i].owner_seg_idx = -1;
        engine->tracks[i].vel_end_ms = -1;
    }
    engine->light.was_off = 1u;
    engine->light.owner_step_idx = -1;
}

void sc_scene_init(struct sc_scene_engine* engine) {
    if (!engine)
        return;
    const struct sc_scene_engine empty = SC_ZERO_INIT;
    *engine = empty;
    sc_init_tracks(engine);
}

void sc_scene_reset(struct sc_scene_engine* engine) {
    if (!engine)
        return;
    const struct sc_scene_engine empty = SC_ZERO_INIT;
    *engine = empty;
    sc_init_tracks(engine);
}

static void sc_end_scene(struct sc_scene_engine* engine, struct sc_scene_slot* slot, uint8_t reason) {
    struct sc_scene_ended* ended = &engine->pending_ends[engine->pending_end_count++];
    ended->scene_id = slot->scene_id;
    ended->reason = reason;
    slot->active = 0u;

    for (int i = 0; i < SC_SCENE_MAX_ACTIVE; ++i) {
        struct sc_scene_slot* other = &engine->slots[i];
        if (other->active && other->start_order > slot->start_order)
            --other->start_order;
    }
}

static int sc_scene_id_in_use(const struct sc_scene_engine* engine, uint32_t id) {
    for (int i = 0; i < SC_SCENE_MAX_ACTIVE; ++i) {
        if (engine->slots[i].active && engine->slots[i].scene_id == id)
            return 1;
    }
    for (int i = 0; i < engine->pending_end_count; ++i) {
        if (engine->pending_ends[i].scene_id == id)
            return 1;
    }
    for (int i = 0; i < SC_SCENE_MAX_TRACKS; ++i) {
        if (engine->tracks[i].owner_scene_id == id)
            return 1;
    }
    return engine->light.owner_scene_id == id;
}

/* Both admission paths must reserve room for the new scene's terminal record. */
static int sc_scene_admission(const struct sc_scene_engine* engine, const struct sc_scene_desc* desc,
                              uint8_t* active_count) {
    int free_idx = -1;
    *active_count = 0u;
    for (int i = 0; i < SC_SCENE_MAX_ACTIVE; ++i) {
        const struct sc_scene_slot* s = &engine->slots[i];
        if (!s->active) {
            if (free_idx < 0)
                free_idx = i;
            continue;
        }
        ++*active_count;
        if (desc->policy == SC_POLICY_REJECT && s->desc.lane == desc->lane &&
            (s->desc.resource_mask & desc->resource_mask) != 0u)
            return -1;
    }

    if (*active_count + engine->pending_end_count >= SC_SCENE_MAX_ACTIVE)
        return -1;

    return free_idx;
}

int sc_scene_can_start(const struct sc_scene_engine* engine, const struct sc_scene_desc* desc) {
    uint8_t active_count;
    return engine && sc_validate_desc(desc, NULL) && sc_scene_admission(engine, desc, &active_count) >= 0;
}

uint32_t sc_scene_start(struct sc_scene_engine* engine, const struct sc_scene_desc* desc, int64_t now_ms) {
    uint32_t track_mask = 0u;
    uint8_t active_count;
    uint32_t id;

    if (!engine || !sc_validate_desc(desc, &track_mask))
        return 0u;
    const int free_idx = sc_scene_admission(engine, desc, &active_count);
    if (free_idx < 0)
        return 0u;

    id = engine->next_scene_id;
    do {
        ++id;
    } while (id == 0u || sc_scene_id_in_use(engine, id));
    engine->next_scene_id = id;

    if (desc->policy == SC_POLICY_REPLACE) {
        for (int i = 0; i < SC_SCENE_MAX_ACTIVE; ++i) {
            struct sc_scene_slot* s = &engine->slots[i];
            if (s->active && s->desc.lane == desc->lane &&
                (s->desc.resource_mask & desc->resource_mask) != 0u) {
                sc_end_scene(engine, s, SC_SCENE_END_REPLACED);
                --active_count;
            }
        }
    }

    struct sc_scene_slot* slot = &engine->slots[free_idx];
    const struct sc_scene_slot empty = SC_ZERO_INIT;
    *slot = empty;
    slot->active = 1u;
    slot->start_order = active_count;
    slot->scene_id = id;
    slot->track_mask = track_mask;
    slot->start_ms = now_ms;
    slot->prev_elapsed_ms = -1;
    slot->desc = *desc;
    return id;
}

int sc_scene_cancel(struct sc_scene_engine* engine, uint32_t scene_id) {
    if (!engine || scene_id == 0u)
        return 0;
    for (int i = 0; i < SC_SCENE_MAX_ACTIVE; ++i) {
        if (engine->slots[i].active && engine->slots[i].scene_id == scene_id) {
            sc_end_scene(engine, &engine->slots[i], SC_SCENE_END_CANCELLED);
            return 1;
        }
    }
    return 0;
}

uint32_t sc_scene_cancel_owner(struct sc_scene_engine* engine, uint32_t owner_id) {
    uint32_t count = 0u;
    if (!engine)
        return 0u;
    for (int i = 0; i < SC_SCENE_MAX_ACTIVE; ++i) {
        if (engine->slots[i].active && engine->slots[i].desc.owner_id == owner_id) {
            sc_end_scene(engine, &engine->slots[i], SC_SCENE_END_CANCELLED);
            ++count;
        }
    }
    return count;
}

static void sc_emit_events_range(const struct sc_scene_slot* slot, int64_t lo_exclusive, int64_t hi_inclusive,
                                 struct sc_scene_step_out* out) {
    for (uint8_t i = 0u; i < slot->desc.event_count; ++i) {
        const struct sc_scene_event* event = &slot->desc.events[i];
        int64_t off = (int64_t)event->offset_ms;
        if (off > lo_exclusive && off <= hi_inclusive) {
            struct sc_scene_event_fired* fired = &out->events[out->event_count++];
            fired->scene_id = slot->scene_id;
            fired->offset_ms = event->offset_ms;
            fired->kind = event->kind;
            fired->payload = event->payload;
        }
    }
}

static int sc_find_active_segment(const struct sc_scene_desc* desc, uint16_t track_id, uint64_t elapsed_ms) {
    int found = -1;
    uint8_t i;
    for (i = 0u; i < desc->segment_count; ++i) {
        const struct sc_track_segment* seg = &desc->segments[i];
        if (seg->track_id != track_id)
            continue;
        if ((uint64_t)seg->offset_ms <= elapsed_ms)
            found = (int)i;
        else
            break;
    }
    return found;
}

static float sc_eval_segment_pos(const struct sc_track_segment* seg, float start_pos, float target_pos,
                                 uint64_t elapsed_ms) {
    uint64_t seg_start = (uint64_t)seg->offset_ms;
    float u;
    float k;

    if (seg->duration_ms == 0u)
        return target_pos;
    if (elapsed_ms <= seg_start)
        u = 0.0f;
    else if (elapsed_ms >= seg_start + (uint64_t)seg->duration_ms)
        u = 1.0f;
    else
        u = (float)(elapsed_ms - seg_start) / (float)seg->duration_ms;

    k = sc_eval_curve(seg->curve, u);
    return start_pos + (target_pos - start_pos) * k;
}

static int sc_find_active_light_step(const struct sc_scene_desc* desc, uint64_t elapsed_ms) {
    int found = -1;
    uint8_t i;
    for (i = 0u; i < desc->light_step_count; ++i) {
        if ((uint64_t)desc->light_steps[i].offset_ms <= elapsed_ms)
            found = (int)i;
        else
            break;
    }
    return found;
}

static void sc_eval_light_step(const struct sc_light_step* step, const struct sc_light_state* ls,
                               uint64_t elapsed_ms, float* out_h, float* out_s, float* out_v) {
    uint64_t step_start = (uint64_t)step->offset_ms;
    uint64_t step_el = (elapsed_ms >= step_start) ? (elapsed_ms - step_start) : 0u;
    float h = 0.0f;
    float s = 0.0f;
    float v = 0.0f;

    switch (step->pattern) {
    case SC_LIGHT_OFF:
        break;
    case SC_LIGHT_SOLID:
        h = sc_wrap_deg360(step->hue_deg);
        s = sc_clamp01(step->sat);
        v = sc_clamp01(step->val);
        break;
    case SC_LIGHT_BLINK: {
        uint64_t period = (uint64_t)step->period_ms;
        uint64_t phase_ms = step_el % period;
        h = sc_wrap_deg360(step->hue_deg);
        s = sc_clamp01(step->sat);
        v = (phase_ms * 2u < period) ? sc_clamp01(step->val) : 0.0f;
        break;
    }
    case SC_LIGHT_BREATH: {
        uint64_t period = (uint64_t)step->period_ms;
        float phase = (float)(step_el % period) / (float)period;
        float factor = 0.5f - 0.5f * cosf(SC_TWO_PI * phase);
        h = sc_wrap_deg360(step->hue_deg);
        s = sc_clamp01(step->sat);
        v = sc_clamp01(step->val) * sc_clamp01(factor);
        break;
    }
    case SC_LIGHT_RAINBOW: {
        uint64_t period = (uint64_t)step->period_ms;
        float phase = (float)(step_el % period) / (float)period;
        h = sc_wrap_deg360(step->hue_deg + 360.0f * phase);
        s = sc_clamp01(step->sat);
        v = sc_clamp01(step->val);
        break;
    }
    case SC_LIGHT_FADE: {
        float u;
        float k;
        if (step->duration_ms == 0u || step_el >= (uint64_t)step->duration_ms)
            u = 1.0f;
        else
            u = (float)step_el / (float)step->duration_ms;
        k = sc_eval_curve(step->curve, u);
        h = sc_wrap_deg360(ls->fade_start_hue + ls->fade_delta_hue * k);
        s = sc_clamp01(ls->fade_start_sat + (ls->fade_target_sat - ls->fade_start_sat) * k);
        v = sc_clamp01(ls->fade_start_val + (ls->fade_target_val - ls->fade_start_val) * k);
        break;
    }
    default:
        break;
    }

    *out_h = h;
    *out_s = s;
    *out_v = v;
}

static void sc_update_min_delay(int64_t* min_delay, int64_t candidate) {
    if (candidate <= 0)
        return;
    if (*min_delay < 0 || candidate < *min_delay)
        *min_delay = candidate;
}

void sc_scene_step(struct sc_scene_engine* engine, int64_t now_ms, struct sc_scene_step_out* out) {
    int i;
    uint16_t tid;
    uint64_t slot_elapsed[SC_SCENE_MAX_ACTIVE] = SC_ZERO_INIT;
    uint32_t slot_cycle[SC_SCENE_MAX_ACTIVE] = SC_ZERO_INIT;
    uint8_t slot_started[SC_SCENE_MAX_ACTIVE] = SC_ZERO_INIT;
    int64_t min_delay = -1;

    if (!out)
        return;
    const struct sc_scene_step_out empty = SC_ZERO_INIT;
    *out = empty;
    out->next_delay_ms = -1;
    if (!engine)
        return;

    /* 1. Integrate any active velocity tracks up to now_ms (or their finite end_ms). */
    for (tid = 0u; tid < SC_SCENE_MAX_TRACKS; ++tid) {
        struct sc_track_state* ts = &engine->tracks[tid];
        if (ts->vel_active) {
            int64_t end_t = now_ms;
            if (ts->vel_end_ms >= 0 && ts->vel_end_ms < end_t)
                end_t = ts->vel_end_ms;
            if (end_t > ts->vel_last_ms) {
                ts->pos += ts->vel * ((float)(end_t - ts->vel_last_ms) / 1000.0f);
            }
            ts->vel_last_ms = now_ms;
        }
    }

    /* 2. Advance scenes, fire discrete events, and expire finished non-looping scenes. */

    for (i = 0; i < SC_SCENE_MAX_ACTIVE; ++i) {
        struct sc_scene_slot* s = &engine->slots[i];
        int64_t raw_elapsed;

        if (!s->active)
            continue;

        raw_elapsed = now_ms - s->start_ms;
        if (raw_elapsed < 0)
            continue;

        slot_started[i] = 1u;

        if (s->desc.duration_ms > 0u && !s->desc.loop) {
            int64_t dur = (int64_t)s->desc.duration_ms;
            int64_t clamped = (raw_elapsed > dur) ? dur : raw_elapsed;
            int64_t lo = s->has_stepped ? s->prev_elapsed_ms : -1;

            sc_emit_events_range(s, lo, clamped, out);
            s->prev_elapsed_ms = clamped;
            s->has_stepped = 1u;

            if (raw_elapsed >= dur) {
                /* Finalize owned track positions at duration_ms before deactivating. */
                for (tid = 0u; tid < SC_SCENE_MAX_TRACKS; ++tid) {
                    struct sc_track_state* ts = &engine->tracks[tid];
                    if (ts->owner_scene_id == s->scene_id && ts->owner_seg_idx >= 0) {
                        const struct sc_track_segment* seg = &s->desc.segments[ts->owner_seg_idx];
                        if (seg->mode != SC_TRACK_VELOCITY) {
                            ts->pos = sc_eval_segment_pos(seg, ts->seg_start_pos, ts->seg_target_pos,
                                                          (uint64_t)dur);
                        }
                        ts->vel_active = 0u;
                        ts->vel = 0.0f;
                    }
                }
                if (engine->light.active && engine->light.owner_scene_id == s->scene_id &&
                    engine->light.owner_step_idx >= 0) {
                    const struct sc_light_step* lstep = &s->desc.light_steps[engine->light.owner_step_idx];
                    sc_eval_light_step(lstep, &engine->light, (uint64_t)dur, &engine->light.cur_hue_deg,
                                       &engine->light.cur_sat, &engine->light.cur_val);
                }
                sc_end_scene(engine, s, SC_SCENE_END_COMPLETED);
                continue;
            }
            slot_elapsed[i] = (uint64_t)raw_elapsed;
            slot_cycle[i] = 0u;
        } else if (s->desc.duration_ms > 0u && s->desc.loop) {
            uint64_t dur = (uint64_t)s->desc.duration_ms;
            uint32_t new_cycle = (uint32_t)((uint64_t)raw_elapsed / dur);
            uint64_t cyc_elapsed = (uint64_t)raw_elapsed % dur;

            if (!s->has_stepped) {
                sc_emit_events_range(s, -1, (int64_t)cyc_elapsed, out);
            } else if (new_cycle == s->prev_cycle) {
                sc_emit_events_range(s, s->prev_elapsed_ms, (int64_t)cyc_elapsed, out);
            } else {
                sc_emit_events_range(s, s->prev_elapsed_ms, (int64_t)(dur - 1u), out);
                sc_emit_events_range(s, -1, (int64_t)cyc_elapsed, out);
            }

            s->prev_cycle = new_cycle;
            s->prev_elapsed_ms = (int64_t)cyc_elapsed;
            s->has_stepped = 1u;
            slot_elapsed[i] = cyc_elapsed;
            slot_cycle[i] = new_cycle;
        } else {
            /* Infinite duration (duration_ms == 0) */
            int64_t lo = s->has_stepped ? s->prev_elapsed_ms : -1;
            sc_emit_events_range(s, lo, raw_elapsed, out);
            s->prev_elapsed_ms = raw_elapsed;
            s->has_stepped = 1u;
            slot_elapsed[i] = (uint64_t)raw_elapsed;
            slot_cycle[i] = 0u;
        }
    }

    out->ended_count = engine->pending_end_count;
    for (i = 0; i < out->ended_count; ++i)
        out->ended[i] = engine->pending_ends[i];
    engine->pending_end_count = 0u;

    /* 3. Compute active_resources, exclusive_active, and next_delay_ms across surviving scenes. */
    for (i = 0; i < SC_SCENE_MAX_ACTIVE; ++i) {
        const struct sc_scene_slot* s = &engine->slots[i];
        uint8_t j;
        uint64_t el;

        if (!s->active)
            continue;

        if (!slot_started[i]) {
            sc_update_min_delay(&min_delay, s->start_ms - now_ms);
            continue;
        }

        out->active_resources |= s->desc.resource_mask;
        if (s->desc.lane == SC_LANE_EXCLUSIVE)
            out->exclusive_active = 1u;

        el = slot_elapsed[i];

        if (s->desc.duration_ms > 0u) {
            sc_update_min_delay(&min_delay, (int64_t)s->desc.duration_ms - (int64_t)el);
        }

        for (j = 0u; j < s->desc.segment_count; ++j) {
            const struct sc_track_segment* seg = &s->desc.segments[j];
            uint64_t seg_start = (uint64_t)seg->offset_ms;
            if (seg_start > el) {
                if (s->desc.duration_ms == 0u || seg_start <= (uint64_t)s->desc.duration_ms)
                    sc_update_min_delay(&min_delay, (int64_t)(seg_start - el));
            }
            if (seg->duration_ms > 0u) {
                uint64_t seg_end = seg_start + (uint64_t)seg->duration_ms;
                if (seg_end > el) {
                    if (s->desc.duration_ms == 0u || seg_end <= (uint64_t)s->desc.duration_ms)
                        sc_update_min_delay(&min_delay, (int64_t)(seg_end - el));
                }
            }
        }

        for (j = 0u; j < s->desc.event_count; ++j) {
            uint64_t ev_off = (uint64_t)s->desc.events[j].offset_ms;
            if (ev_off > el) {
                if (s->desc.duration_ms == 0u || ev_off <= (uint64_t)s->desc.duration_ms)
                    sc_update_min_delay(&min_delay, (int64_t)(ev_off - el));
            }
        }

        for (j = 0u; j < s->desc.light_step_count; ++j) {
            const struct sc_light_step* lstep = &s->desc.light_steps[j];
            uint64_t ls_start = (uint64_t)lstep->offset_ms;
            if (ls_start > el) {
                if (s->desc.duration_ms == 0u || ls_start <= (uint64_t)s->desc.duration_ms)
                    sc_update_min_delay(&min_delay, (int64_t)(ls_start - el));
            }
            if (lstep->duration_ms > 0u) {
                uint64_t ls_end = ls_start + (uint64_t)lstep->duration_ms;
                if (ls_end > el) {
                    if (s->desc.duration_ms == 0u || ls_end <= (uint64_t)s->desc.duration_ms)
                        sc_update_min_delay(&min_delay, (int64_t)(ls_end - el));
                }
            }
        }
    }

    /* 4. Per-track arbitration, Sample view evaluation, and Segment view command emission. */
    for (tid = 0u; tid < SC_SCENE_MAX_TRACKS; ++tid) {
        int win_idx = -1;
        uint32_t bit = 1u << tid;
        struct sc_track_state* ts = &engine->tracks[tid];

        for (i = 0; i < SC_SCENE_MAX_ACTIVE; ++i) {
            const struct sc_scene_slot* s = &engine->slots[i];
            if (!s->active || !slot_started[i])
                continue;
            if ((s->track_mask & bit) == 0u)
                continue;
            if (win_idx < 0 || s->desc.lane > engine->slots[win_idx].desc.lane ||
                (s->desc.lane == engine->slots[win_idx].desc.lane &&
                 s->start_order > engine->slots[win_idx].start_order)) {
                win_idx = i;
            }
        }

        if (win_idx < 0) {
            ts->owner_scene_id = 0u;
            ts->owner_cycle = 0u;
            ts->owner_seg_idx = -1;
            ts->vel_active = 0u;
            ts->vel = 0.0f;
            ts->vel_end_ms = -1;
            continue;
        }

        {
            const struct sc_scene_slot* win = &engine->slots[win_idx];
            uint64_t el = slot_elapsed[win_idx];
            uint32_t cyc = slot_cycle[win_idx];
            int seg_idx = sc_find_active_segment(&win->desc, tid, el);

            if (seg_idx < 0) {
                ts->owner_scene_id = win->scene_id;
                ts->owner_cycle = cyc;
                ts->owner_seg_idx = -1;
                ts->vel_active = 0u;
                ts->vel = 0.0f;
                ts->vel_end_ms = -1;
                continue;
            }

            {
                const struct sc_track_segment* seg = &win->desc.segments[seg_idx];
                int entered = (ts->owner_scene_id != win->scene_id || ts->owner_cycle != cyc ||
                               ts->owner_seg_idx != (int16_t)seg_idx);
                uint64_t seg_end = (uint64_t)seg->offset_ms + (uint64_t)seg->duration_ms;

                if (entered) {
                    float start_pos = ts->pos;
                    float target_pos = seg->value;
                    uint32_t rem_ms = 0u;

                    if (ts->owner_scene_id == win->scene_id && ts->owner_cycle == cyc &&
                        ts->owner_seg_idx >= 0) {
                        const struct sc_track_segment* prev = &win->desc.segments[ts->owner_seg_idx];
                        if (prev->mode != SC_TRACK_VELOCITY)
                            start_pos = ts->pos = ts->seg_target_pos;
                    }

                    if (seg->mode == SC_TRACK_POS_ABS) {
                        if (ts->was_velocity)
                            start_pos = target_pos + sc_wrap_pi(ts->pos - target_pos);
                        ts->was_velocity = 0u;
                        ts->vel_active = 0u;
                        ts->vel = 0.0f;
                        ts->vel_end_ms = -1;
                    } else if (seg->mode == SC_TRACK_POS_REL) {
                        if (ts->was_velocity)
                            start_pos = sc_wrap_pi(ts->pos);
                        target_pos = start_pos + seg->value;
                        ts->was_velocity = 0u;
                        ts->vel_active = 0u;
                        ts->vel = 0.0f;
                        ts->vel_end_ms = -1;
                    } else {
                        /* SC_TRACK_VELOCITY */
                        ts->was_velocity = 1u;
                        ts->vel_last_ms = now_ms;
                        uint64_t end = seg->duration_ms == 0u ? UINT64_MAX : seg_end;
                        if (!win->desc.loop && win->desc.duration_ms != 0u &&
                            (uint64_t)win->desc.duration_ms < end)
                            end = win->desc.duration_ms;
                        ts->vel_active = el < end;
                        ts->vel = ts->vel_active ? seg->value : 0.0f;
                        ts->vel_end_ms =
                            (ts->vel_active && end != UINT64_MAX) ? now_ms + (int64_t)(end - el) : -1;
                    }

                    ts->owner_scene_id = win->scene_id;
                    ts->owner_cycle = cyc;
                    ts->owner_seg_idx = (int16_t)seg_idx;
                    ts->seg_start_pos = start_pos;
                    ts->seg_target_pos = target_pos;

                    if (seg->duration_ms > 0u && el < seg_end)
                        rem_ms = (uint32_t)(seg_end - el);

                    if (out->cmd_count < SC_SCENE_MAX_TRACKS) {
                        struct sc_track_cmd* cmd = &out->cmds[out->cmd_count++];
                        cmd->track_id = tid;
                        cmd->mode = seg->mode;
                        cmd->curve = seg->curve;
                        cmd->scene_id = win->scene_id;
                        cmd->remaining_ms = rem_ms;
                        cmd->value = target_pos;
                    }
                }

                /* Sample view */
                out->samples[tid].active = 1u;
                out->samples[tid].mode = seg->mode;
                out->samples[tid].scene_id = win->scene_id;

                if (seg->mode == SC_TRACK_VELOCITY) {
                    if (seg->duration_ms == 0u || el < seg_end) {
                        out->samples[tid].value = seg->value;
                        ts->vel = seg->value;
                        ts->vel_active = 1u;
                    } else {
                        out->samples[tid].value = 0.0f;
                        ts->vel = 0.0f;
                        ts->vel_active = 0u;
                    }
                } else {
                    float pos = sc_eval_segment_pos(seg, ts->seg_start_pos, ts->seg_target_pos, el);
                    ts->pos = pos;
                    out->samples[tid].value = pos;
                }
            }
        }
    }

    /* 5. LED channel arbitration, pattern evaluation, and continuous HSV fade. */
    {
        int light_win_idx = -1;
        struct sc_light_state* ls = &engine->light;

        for (i = 0; i < SC_SCENE_MAX_ACTIVE; ++i) {
            const struct sc_scene_slot* s = &engine->slots[i];
            if (!s->active || !slot_started[i])
                continue;
            if ((s->desc.resource_mask & SC_RES_LIGHT) == 0u || s->desc.light_step_count == 0u)
                continue;
            if (light_win_idx < 0 || s->desc.lane > engine->slots[light_win_idx].desc.lane ||
                (s->desc.lane == engine->slots[light_win_idx].desc.lane &&
                 s->start_order > engine->slots[light_win_idx].start_order)) {
                light_win_idx = i;
            }
        }

        if (light_win_idx < 0) {
            out->light.active = 0u;
            out->light.changed = ls->active ? 1u : 0u;
            ls->active = 0u;
            ls->was_off = 1u;
            ls->owner_scene_id = 0u;
            ls->owner_cycle = 0u;
            ls->owner_step_idx = -1;
        } else {
            const struct sc_scene_slot* win = &engine->slots[light_win_idx];
            uint64_t el = slot_elapsed[light_win_idx];
            uint32_t cyc = slot_cycle[light_win_idx];
            int step_idx = sc_find_active_light_step(&win->desc, el);

            if (step_idx < 0) {
                out->light.active = 0u;
                out->light.changed = ls->active ? 1u : 0u;
                ls->active = 0u;
                ls->was_off = 1u;
                ls->owner_scene_id = win->scene_id;
                ls->owner_cycle = cyc;
                ls->owner_step_idx = -1;
            } else {
                const struct sc_light_step* step = &win->desc.light_steps[step_idx];
                int entered = (!ls->active || ls->owner_scene_id != win->scene_id || ls->owner_cycle != cyc ||
                               ls->owner_step_idx != (int16_t)step_idx);
                uint32_t rem_ms = 0u;
                float h = 0.0f;
                float s_val = 0.0f;
                float v_val = 0.0f;

                if (entered && step->pattern == SC_LIGHT_FADE) {
                    if (!ls->active || ls->was_off) {
                        ls->fade_start_hue = step->hue_deg;
                        ls->fade_start_sat = sc_clamp01(step->sat);
                        ls->fade_start_val = 0.0f;
                    } else {
                        ls->fade_start_hue = ls->cur_hue_deg;
                        ls->fade_start_sat = ls->cur_sat;
                        ls->fade_start_val = ls->cur_val;
                    }
                    ls->fade_target_sat = sc_clamp01(step->sat);
                    ls->fade_target_val = sc_clamp01(step->val);
                    if (step->hue_mode == SC_HUE_DIRECT) {
                        ls->fade_delta_hue = step->hue_deg - ls->fade_start_hue;
                    } else {
                        ls->fade_delta_hue = sc_shortest_hue_delta(ls->fade_start_hue, step->hue_deg);
                    }
                }

                sc_eval_light_step(step, ls, el, &h, &s_val, &v_val);

                if (step->duration_ms > 0u) {
                    uint64_t step_end = (uint64_t)step->offset_ms + (uint64_t)step->duration_ms;
                    if (el < step_end)
                        rem_ms = (uint32_t)(step_end - el);
                } else {
                    uint64_t end_t = 0u;
                    int has_end = 0;
                    if ((uint8_t)(step_idx + 1) < win->desc.light_step_count) {
                        end_t = (uint64_t)win->desc.light_steps[step_idx + 1].offset_ms;
                        has_end = 1;
                    }
                    if (win->desc.duration_ms > 0u) {
                        uint64_t dur_u = (uint64_t)win->desc.duration_ms;
                        if (!has_end || dur_u < end_t) {
                            end_t = dur_u;
                            has_end = 1;
                        }
                    }
                    if (has_end && el < end_t)
                        rem_ms = (uint32_t)(end_t - el);
                }

                ls->active = 1u;
                ls->was_off = (step->pattern == SC_LIGHT_OFF) ? 1u : 0u;
                ls->owner_scene_id = win->scene_id;
                ls->owner_cycle = cyc;
                ls->owner_step_idx = (int16_t)step_idx;
                ls->cur_hue_deg = h;
                ls->cur_sat = s_val;
                ls->cur_val = v_val;

                out->light.active = 1u;
                out->light.changed = entered ? 1u : 0u;
                out->light.pattern = step->pattern;
                out->light.scene_id = win->scene_id;
                out->light.period_ms = step->period_ms;
                out->light.remaining_ms = rem_ms;
                out->light.hue_deg = h;
                out->light.sat = s_val;
                out->light.val = v_val;
                sc_hsv_to_rgb(h, s_val, v_val, &out->light.r, &out->light.g, &out->light.b);
            }
        }
    }

    if (min_delay < 0)
        out->next_delay_ms = -1;
    else if (min_delay > INT32_MAX)
        out->next_delay_ms = INT32_MAX;
    else
        out->next_delay_ms = (int32_t)min_delay;
}
