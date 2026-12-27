#pragma once
#include "stackchan/curve.hpp"
#include "stackchan/timeline_abi.h"
namespace stackchan {
struct WidgetHandle {
    uint32_t session{};
    uint16_t id{};
};
enum class TimelineCurve : uint8_t { linear = 0, quadEaseOut = 1 };
static_assert(uint16_t(TimelineCurve::linear) == SC_TIMELINE_LINEAR);
static_assert(uint16_t(TimelineCurve::quadEaseOut) == SC_TIMELINE_QUAD_OUT);
struct TimelineStart {
    bool specified{};
    int32_t value{};
    constexpr TimelineStart() = default;
    constexpr TimelineStart(int32_t initial) : specified(true), value(initial) {}
};
struct TimelineStep {
    uint16_t lane, offsetMs, durationMs;
    TimelineCurve curve = TimelineCurve::linear;
    int32_t target;
    TimelineStart start{};
};
struct TimelineHandle {
    uint32_t id{};
    Status play(const TimelineStep* steps, unsigned count) const {
        if (!steps || !count || count > SC_TIMELINE_STEPS)
            return Status::err(SC_INVALID);
        struct {
            sc_timeline_plan plan;
            sc_timeline_starts extension;
        } packet{{id, count, {}}, {}};
        sc_timeline_starts starts{};
        for (unsigned i = 0; i < count; ++i) {
            const auto& s = steps[i];
            if (s.start.specified) {
                starts.mask |= 1u << i;
                starts.values[i] = s.start.value;
            }
            switch (s.curve) {
            case TimelineCurve::linear:
            case TimelineCurve::quadEaseOut:
                break;
            default:
                return Status::err(SC_INVALID);
            }
            packet.plan.steps[i] = {s.lane, s.offsetMs, s.durationMs, uint16_t(s.curve), s.target};
        }
        uint32_t bytes = offsetof(sc_timeline_plan, steps) + count * sizeof(sc_timeline_step);
        if (starts.mask) {
            detail::copy(reinterpret_cast<uint8_t*>(&packet) + bytes, &starts, sizeof(starts));
            bytes += sizeof(starts);
        }
        return detail::call(SC_TIMELINE_PLAY, &packet, bytes);
    }
    Status to(int32_t target, uint16_t durationMs, TimelineCurve curve = TimelineCurve::quadEaseOut) const {
        TimelineStep step{0, 0, durationMs, curve, target};
        return play(&step, 1);
    }
    Result<sc_timeline_sample> sample(uint16_t lane = 0) const {
        sc_timeline_read r{id, lane, {}};
        return detail::call(SC_TIMELINE_SAMPLE, &r, sizeof(r)).map([&](Unit) { return r.sample; });
    }
    Status close() const {
        uint32_t handle = id;
        return detail::call(SC_TIMELINE_CLOSE, &handle, sizeof(handle));
    }
    Status bindX(WidgetHandle node, uint16_t lane = 0) const { return bind(node, lane, SC_TIMELINE_X); }
    Status bindY(WidgetHandle node, uint16_t lane = 0) const { return bind(node, lane, SC_TIMELINE_Y); }

  private:
    Status bind(WidgetHandle node, uint16_t lane, uint16_t axis) const {
        sc_timeline_binding b{id, node.session, lane, node.id, axis, 0};
        return detail::call(SC_TIMELINE_BIND, &b, sizeof(b));
    }
};
namespace detail {
inline Result<TimelineHandle> createTimeline(int32_t initial, uint32_t scope) {
    sc_timeline_create request{scope, 0, initial};
    return call(SC_TIMELINE_CREATE, &request, sizeof(request)).map([&](Unit) {
        return TimelineHandle{request.handle};
    });
}
} // namespace detail
} // namespace stackchan
