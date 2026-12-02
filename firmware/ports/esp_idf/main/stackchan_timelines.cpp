#include "stackchan_timelines.hpp"
#include <src/misc/lv_anim_timeline_private.h>
#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
#include "esp_log.h"
#endif
#endif
namespace stackchan::animation {
namespace {
int32_t interpolate(const lv_anim_t* a, bool quad) {
    const int64_t delta = int64_t(a->end_value) - a->start_value;
    const uint64_t d = a->duration;
    const uint64_t t = std::clamp<int32_t>(a->act_time, 0, a->duration);
    const uint64_t weight = t * (quad ? 2 * d - t : d);
    const uint64_t magnitude = delta < 0 ? -delta : delta;
    const int64_t change = (magnitude * weight + d * d / 2) / (d * d);
    return int32_t(a->start_value + (delta < 0 ? -change : change));
}
int32_t quadratic(const lv_anim_t* a) {
    return interpolate(a, true);
}
int32_t linear(const lv_anim_t* a) {
    return interpolate(a, false);
}
void storeValue(void* output, int32_t value) {
    *static_cast<int32_t*>(output) = value;
}
} // namespace
// LVGL 9.6 grows its descriptor array with an unchecked realloc. These bounded
// descriptors stay owned by the render task while LVGL seeks the timeline.
struct Renderer::Slot::Storage {
    lv_anim_timeline_t track{};
    std::array<lv_anim_timeline_dsc_t, SC_TIMELINE_STEPS> segments{};
};
Renderer::Slot::Slot() = default;
Renderer::Slot::~Slot() {
    clear();
}
void Renderer::Slot::clear() {
    timeline.reset();
    runtime.release();
}
void Renderer::Slot::begin(const Command& command, uint32_t now) {
    if (!timeline)
        timeline.reset(new (std::nothrow) Storage);
    if (timeline) {
        runtime.acquire();
        timeline->track = {};
        timeline->track.anim_dsc = timeline->segments.data();
        timeline->track.anim_dsc_cnt = command.count;
    }
    handle = command.handle;
    revision = command.revision;
    start = now;
#if defined(ESP_PLATFORM) && CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
    if (command.count == 1) {
        const auto& step = command.steps[0];
        const auto source = (command.starts.mask & 1u) ? command.starts.values[0] : command.values[step.lane];
        ESP_LOGI("ui-timeline",
                 "begin owner=%s handle=%lu revision=%lu start=%lu from=%ld to=%ld duration=%u curve=%u",
                 command.owner == Owner::host ? "host" : "mod", (unsigned long)handle,
                 (unsigned long)revision, (unsigned long)start, (long)source, (long)step.target,
                 unsigned(step.duration_ms), unsigned(step.curve));
    }
#endif
    duration = 0;
    values = command.values;
    auto targets = values;
    for (unsigned i = 0; i < command.count; ++i) {
        auto step = command.steps[i];
        if (timeline) {
            lv_anim_t a;
            lv_anim_init(&a);
            lv_anim_set_var(&a, &values[step.lane]);
            lv_anim_set_exec_cb(&a, storeValue);
            lv_anim_set_duration(&a, step.duration_ms);
            const auto startValue =
                (command.starts.mask & (1u << i)) ? command.starts.values[i] : targets[step.lane];
            lv_anim_set_values(&a, startValue, step.target);
            lv_anim_set_path_cb(&a, step.curve == SC_TIMELINE_QUAD_OUT ? quadratic : linear);
            lv_anim_set_early_apply(&a, false);
            auto& segment = timeline->segments[i];
            segment = {};
            segment.anim = a;
            segment.start_time = step.offset_ms;
        }
        targets[step.lane] = step.target;
        duration = std::max(duration, uint32_t(step.offset_ms) + step.duration_ms);
    }
    if (!timeline)
        values = targets;
}
void Renderer::tick(expression::DrawerModel& drawer, uint32_t now) {
    for (unsigned i = 0; i < slots_.size(); ++i) {
        auto& slot = slots_[i];
        Command command;
        if (!drawer.timelines.snapshot(i, command)) {
            slot.clear();
            continue;
        }
        if (command.running) {
            if (!slot.timeline || slot.handle != command.handle || slot.revision != command.revision)
                slot.begin(command, now);
            const uint32_t elapsed = std::min(now - slot.start, slot.duration);
            if (slot.timeline) {
                uint16_t progress =
                    (uint64_t(elapsed) * LV_ANIM_TIMELINE_PROGRESS_MAX + slot.duration - 1) / slot.duration;
                lv_anim_timeline_set_progress(&slot.timeline->track, progress);
            }
            bool running = slot.timeline && elapsed < slot.duration;
            if (!drawer.timelines.publish(i, command, slot.values, running))
                continue;
            command.values = slot.values;
            if (!running)
                slot.clear();
        } else
            slot.clear();
        for (auto& b : command.bindings)
            if (b.session)
                drawer.applyAnimation(b, command.values[b.lane]);
    }
}
} // namespace stackchan::animation
