#include "stackchan_timelines.hpp"
#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
#include "esp_log.h"
#endif
#endif
namespace stackchan::animation {
namespace {
int32_t interpolate(int32_t from, const sc_timeline_step& step, uint32_t elapsed) {
    const int64_t delta = int64_t(step.target) - from;
    const uint64_t d = step.duration_ms;
    const uint64_t t = elapsed;
    const uint64_t weight = t * (step.curve == SC_TIMELINE_QUAD_OUT ? 2 * d - t : d);
    const uint64_t magnitude = delta < 0 ? -delta : delta;
    const int64_t change = (magnitude * weight + d * d / 2) / (d * d);
    return int32_t(from + (delta < 0 ? -change : change));
}
} // namespace

void Renderer::Slot::begin(const Command& command, uint32_t now) {
    initial = command.values;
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
}

bool Renderer::Slot::sample(Command& command, uint32_t now) const {
    // Steps on a lane are ordered and never overlap. Replaying from its initial
    // value keeps the result independent of skipped frames and rounding.
    command.values = initial;
    const uint32_t elapsed = now - start;
    bool running = false;
    for (unsigned i = 0; i < command.count; ++i) {
        const auto& step = command.steps[i];
        auto& value = command.values[step.lane];
        if (elapsed >= uint32_t(step.offset_ms) + step.duration_ms) {
            value = step.target;
            continue;
        }
        running = true;
        if (elapsed >= step.offset_ms) {
            const auto from = (command.starts.mask & (1u << i)) ? command.starts.values[i] : value;
            value = interpolate(from, step, elapsed - step.offset_ms);
        }
    }
    return running;
}

void Renderer::tick(expression::DrawerModel& drawer, uint32_t now) {
    for (unsigned i = 0; i < slots_.size(); ++i) {
        Command command;
        if (!drawer.timelines.snapshot(i, command))
            continue;
        if (command.running) {
            auto& slot = slots_[i];
            if (slot.handle != command.handle || slot.revision != command.revision)
                slot.begin(command, now);
            const bool running = slot.sample(command, now);
            if (!drawer.timelines.publish(i, command, command.values, running))
                continue;
        }
        for (auto& b : command.bindings)
            if (b.session)
                drawer.applyAnimation(b, command.values[b.lane]);
    }
}
} // namespace stackchan::animation
