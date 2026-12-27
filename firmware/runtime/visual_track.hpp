#pragma once
#include "stackchan/scene_abi.h"
#include <chrono>
#include <cmath>

namespace stackchan {
struct VisualTrack {
    sc_animation animation{};
    int64_t start{};
    bool loop{};
    static int64_t now() {
        using namespace std::chrono;
        return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
    }
    bool valid() const {
        const auto& a = animation;
        if (!a.count || a.count > SC_SCENE_CUES || a.hands_mask > 3 || a.keys[0].ms)
            return false;
        for (unsigned i = 0; i < a.count; ++i) {
            const auto& k = a.keys[i];
            if (k.ms > a.plan.duration_ms || (i && k.ms <= a.keys[i - 1].ms) ||
                !(k.scale >= .5f && k.scale <= 1.6f && std::abs(k.x) <= 160 && std::abs(k.y) <= 120 &&
                  std::abs(k.z) <= 80 && std::abs(k.yaw) <= 1 && std::abs(k.pitch) <= 1 &&
                  std::abs(k.roll) <= 3.15f))
                return false;
            for (const auto& h : k.hands) {
                if (!(h.x >= 0 && h.x <= 320 && h.y >= 0 && h.y <= 240 && std::abs(h.yaw) <= 6.29f &&
                      std::abs(h.pitch) <= 6.29f && std::abs(h.roll) <= 6.29f))
                    return false;
                for (float c : h.curl)
                    if (!(c >= 0 && c <= 1))
                        return false;
            }
        }
        return true;
    }
    bool sample(int64_t at, sc_visual_key& out) const {
        const auto& a = animation;
        if (at < start || !a.plan.duration_ms || !a.count)
            return false;
        const auto elapsed = at - start;
        if (!loop && elapsed >= a.plan.duration_ms)
            return false;
        const auto t = uint32_t(elapsed % a.plan.duration_ms);
        unsigned i = 0;
        while (i + 1 < a.count && a.keys[i + 1].ms <= t)
            ++i;
        out = a.keys[i];
        if (i + 1 == a.count)
            return true;
        const auto& next = a.keys[i + 1];
        float f = float(t - out.ms) / (next.ms - out.ms);
        f = f * f * (3 - 2 * f);
        auto mix = [f](float& x, float y) { x += (y - x) * f; };
        mix(out.x, next.x);
        mix(out.y, next.y);
        mix(out.z, next.z);
        mix(out.yaw, next.yaw);
        mix(out.pitch, next.pitch);
        mix(out.roll, next.roll);
        mix(out.scale, next.scale);
        for (int j = 0; j < 2; ++j) {
            auto& h = out.hands[j];
            const auto& b = next.hands[j];
            mix(h.x, b.x);
            mix(h.y, b.y);
            mix(h.yaw, b.yaw);
            mix(h.pitch, b.pitch);
            mix(h.roll, b.roll);
            for (int n = 0; n < 4; ++n)
                mix(h.curl[n], b.curl[n]);
        }
        return true;
    }
};
} // namespace stackchan
