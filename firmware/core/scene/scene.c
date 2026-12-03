#include "scene.h"
#include <math.h>
#include <string.h>

static const float SC_PI = 3.14159265358979323846f;
static const float SC_TWO_PI = 6.28318530717958647692f;

static float sc_wrap_pi(float angle) {
    float r = fmodf(angle + SC_PI, SC_TWO_PI);
    if (r < 0.0f)
        r += SC_TWO_PI;
    return r - SC_PI;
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
    uint8_t has_prev[SC_SCENE_MAX_TRACKS];
    uint8_t prev_inf[SC_SCENE_MAX_TRACKS];
    uint8_t prev_zero_dur[SC_SCENE_MAX_TRACKS];
    uint64_t prev_end[SC_SCENE_MAX_TRACKS];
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
    if (desc->loop && desc->duration_ms == 0u)
        return 0;

    memset(has_prev, 0, sizeof(has_prev));
    memset(prev_inf, 0, sizeof(prev_inf));
    memset(prev_zero_dur, 0, sizeof(prev_zero_dur));
    memset(prev_end, 0, sizeof(prev_end));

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

    *out_track_mask = track_mask;
    return 1;
}

static void sc_init_tracks(struct sc_scene_engine* engine) {
    int i;
    for (i = 0; i < SC_SCENE_MAX_TRACKS; ++i) {
        engine->tracks[i].owner_seg_idx = -1;
        engine->tracks[i].vel_end_ms = -1;
    }
}

void sc_scene_init(struct sc_scene_engine* engine) {
    if (!engine)
        return;
    memset(engine, 0, sizeof(*engine));
    sc_init_tracks(engine);
}

void sc_scene_reset(struct sc_scene_engine* engine) {
    if (!engine)
        return;
    memset(engine, 0, sizeof(*engine));
    sc_init_tracks(engine);
}

uint32_t sc_scene_start(
    struct sc_scene_engine* engine,
    const struct sc_scene_desc* desc,
    int64_t now_ms) {
    uint32_t track_mask = 0u;
    int free_idx = -1;
    int evict_idx = -1;
    int i;
    uint32_t id;
    struct sc_scene_slot* slot;

    if (!engine || !sc_validate_desc(desc, &track_mask))
        return 0u;

    for (i = 0; i < SC_SCENE_MAX_ACTIVE; ++i) {
        const struct sc_scene_slot* s = &engine->slots[i];
        if (!s->active) {
            if (free_idx < 0)
                free_idx = i;
            continue;
        }
        if (s->desc.lane == desc->lane && (s->desc.resource_mask & desc->resource_mask) != 0u) {
            if (desc->policy == SC_POLICY_REJECT)
                return 0u;
            if (evict_idx < 0)
                evict_idx = i;
        }
    }

    if (free_idx < 0 && evict_idx < 0)
        return 0u;

    if (desc->policy == SC_POLICY_REPLACE) {
        for (i = 0; i < SC_SCENE_MAX_ACTIVE; ++i) {
            struct sc_scene_slot* s = &engine->slots[i];
            if (s->active &&
                s->desc.lane == desc->lane &&
                (s->desc.resource_mask & desc->resource_mask) != 0u) {
                s->active = 0u;
                if (free_idx < 0)
                    free_idx = i;
            }
        }
    }

    id = engine->next_scene_id + 1u;
    if (id == 0u)
        id = 1u;
    engine->next_scene_id = id;

    slot = &engine->slots[free_idx];
    memset(slot, 0, sizeof(*slot));
    slot->active = 1u;
    slot->has_stepped = 0u;
    slot->scene_id = id;
    slot->track_mask = track_mask;
    slot->start_ms = now_ms;
    slot->prev_elapsed_ms = -1;
    slot->prev_cycle = 0u;
    slot->desc = *desc;
    return id;
}

int sc_scene_cancel(struct sc_scene_engine* engine, uint32_t scene_id) {
    int i;
    if (!engine || scene_id == 0u)
        return 0;
    for (i = 0; i < SC_SCENE_MAX_ACTIVE; ++i) {
        if (engine->slots[i].active && engine->slots[i].scene_id == scene_id) {
            engine->slots[i].active = 0u;
            return 1;
        }
    }
    return 0;
}

uint32_t sc_scene_cancel_owner(struct sc_scene_engine* engine, uint32_t owner_id) {
    int i;
    uint32_t count = 0u;
    if (!engine)
        return 0u;
    for (i = 0; i < SC_SCENE_MAX_ACTIVE; ++i) {
        if (engine->slots[i].active && engine->slots[i].desc.owner_id == owner_id) {
            engine->slots[i].active = 0u;
            ++count;
        }
    }
    return count;
}

static void sc_emit_events_range(
    const struct sc_scene_desc* desc,
    int64_t lo_exclusive,
    int64_t hi_inclusive,
    struct sc_scene_step_out* out) {
    uint8_t i;
    for (i = 0u; i < desc->event_count; ++i) {
        int64_t off = (int64_t)desc->events[i].offset_ms;
        if (off > lo_exclusive && off <= hi_inclusive) {
            if (out->event_count < SC_SCENE_MAX_EVENTS) {
                out->events[out->event_count++] = desc->events[i];
            }
        }
    }
}

static int sc_find_active_segment(
    const struct sc_scene_desc* desc,
    uint16_t track_id,
    uint64_t elapsed_ms) {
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

static float sc_eval_segment_pos(
    const struct sc_track_segment* seg,
    float start_pos,
    float target_pos,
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

static void sc_update_min_delay(int64_t* min_delay, int64_t candidate) {
    if (candidate <= 0)
        return;
    if (*min_delay < 0 || candidate < *min_delay)
        *min_delay = candidate;
}

void sc_scene_step(
    struct sc_scene_engine* engine,
    int64_t now_ms,
    struct sc_scene_step_out* out) {
    int i;
    uint16_t tid;
    uint64_t slot_elapsed[SC_SCENE_MAX_ACTIVE];
    uint32_t slot_cycle[SC_SCENE_MAX_ACTIVE];
    uint8_t slot_started[SC_SCENE_MAX_ACTIVE];
    int64_t min_delay = -1;

    if (!out)
        return;
    memset(out, 0, sizeof(*out));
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
    memset(slot_elapsed, 0, sizeof(slot_elapsed));
    memset(slot_cycle, 0, sizeof(slot_cycle));
    memset(slot_started, 0, sizeof(slot_started));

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

            sc_emit_events_range(&s->desc, lo, clamped, out);
            s->prev_elapsed_ms = clamped;
            s->has_stepped = 1u;

            if (raw_elapsed >= dur) {
                /* Finalize owned track positions at duration_ms before deactivating. */
                for (tid = 0u; tid < SC_SCENE_MAX_TRACKS; ++tid) {
                    struct sc_track_state* ts = &engine->tracks[tid];
                    if (ts->owner_scene_id == s->scene_id && ts->owner_seg_idx >= 0) {
                        const struct sc_track_segment* seg = &s->desc.segments[ts->owner_seg_idx];
                        if (seg->mode != SC_TRACK_VELOCITY) {
                            ts->pos = sc_eval_segment_pos(
                                seg, ts->seg_start_pos, ts->seg_target_pos, (uint64_t)dur);
                        }
                        ts->vel_active = 0u;
                        ts->vel = 0.0f;
                    }
                }
                s->active = 0u;
                continue;
            }
            slot_elapsed[i] = (uint64_t)raw_elapsed;
            slot_cycle[i] = 0u;
        } else if (s->desc.duration_ms > 0u && s->desc.loop) {
            uint64_t dur = (uint64_t)s->desc.duration_ms;
            uint32_t new_cycle = (uint32_t)((uint64_t)raw_elapsed / dur);
            uint64_t cyc_elapsed = (uint64_t)raw_elapsed % dur;

            if (!s->has_stepped) {
                sc_emit_events_range(&s->desc, -1, (int64_t)cyc_elapsed, out);
            } else if (new_cycle == s->prev_cycle) {
                sc_emit_events_range(&s->desc, s->prev_elapsed_ms, (int64_t)cyc_elapsed, out);
            } else {
                sc_emit_events_range(&s->desc, s->prev_elapsed_ms, (int64_t)(dur - 1u), out);
                sc_emit_events_range(&s->desc, -1, (int64_t)cyc_elapsed, out);
            }

            s->prev_cycle = new_cycle;
            s->prev_elapsed_ms = (int64_t)cyc_elapsed;
            s->has_stepped = 1u;
            slot_elapsed[i] = cyc_elapsed;
            slot_cycle[i] = new_cycle;
        } else {
            /* Infinite duration (duration_ms == 0) */
            int64_t lo = s->has_stepped ? s->prev_elapsed_ms : -1;
            sc_emit_events_range(&s->desc, lo, raw_elapsed, out);
            s->prev_elapsed_ms = raw_elapsed;
            s->has_stepped = 1u;
            slot_elapsed[i] = (uint64_t)raw_elapsed;
            slot_cycle[i] = 0u;
        }
    }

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
            if (win_idx < 0 ||
                s->desc.lane > engine->slots[win_idx].desc.lane ||
                (s->desc.lane == engine->slots[win_idx].desc.lane &&
                 s->scene_id > engine->slots[win_idx].scene_id)) {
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
                int entered = (ts->owner_scene_id != win->scene_id ||
                               ts->owner_cycle != cyc ||
                               ts->owner_seg_idx != (int16_t)seg_idx);
                uint64_t seg_end = (uint64_t)seg->offset_ms + (uint64_t)seg->duration_ms;

                if (entered) {
                    float start_pos = ts->pos;
                    float target_pos = seg->value;
                    uint32_t rem_ms = 0u;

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
                        if (seg->duration_ms == 0u) {
                            ts->vel = seg->value;
                            ts->vel_active = 1u;
                            ts->vel_end_ms = -1;
                        } else if (el < seg_end) {
                            ts->vel = seg->value;
                            ts->vel_active = 1u;
                            ts->vel_end_ms = now_ms + (int64_t)(seg_end - el);
                        } else {
                            ts->vel = 0.0f;
                            ts->vel_active = 0u;
                            ts->vel_end_ms = -1;
                        }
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
                    float pos = sc_eval_segment_pos(
                        seg, ts->seg_start_pos, ts->seg_target_pos, el);
                    ts->pos = pos;
                    out->samples[tid].value = pos;
                }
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
