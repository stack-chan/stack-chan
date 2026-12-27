#pragma once
#include "stackchan/mod_abi.h"
#include "stackchan/scene_abi.h"
#include <cstddef>
#include <cstring>

// Keep the C engine's SC_LIGHT_* enumerators separate from the MOD ABI opcodes.
namespace scene_core {
#include "../core/scene/scene.h"
}

namespace stackchan::scene_host {
// Polling and host-driven events use one engine. Only the polling client
// advances the clock of a compatibility plan.
class ModScene {
  protected:
    scene_core::sc_scene_engine engine_{};
    bool polling_{};

    void resetPolling() {
        if (!polling_)
            return;
        const auto lastId = engine_.next_scene_id;
        scene_core::sc_scene_reset(&engine_);
        engine_.next_scene_id = lastId;
        polling_ = false;
    }

  public:
    ModScene() { scene_core::sc_scene_init(&engine_); }
    int32_t call(uint32_t op, void* data, uint32_t size, int64_t now) {
        using namespace scene_core;
        if (op == SC_SCENE_STOP && !size) {
            resetPolling();
            return SC_OK;
        }
        if (op == SC_SCENE_PLAY && size == sizeof(sc_cue_plan)) {
            sc_cue_plan p;
            std::memcpy(&p, data, sizeof(p));
            if (!p.count || p.count > SC_SCENE_CUES || !p.duration_ms || p.duration_ms > 30000)
                return SC_INVALID;
            sc_scene_desc desc{};
            desc.duration_ms = p.duration_ms;
            desc.lane = SC_LANE_REACTION;
            desc.resource_mask = SC_RES_EXPRESSION;
            desc.event_count = p.count;
            for (unsigned i = 0; i < p.count; ++i) {
                auto cue = p.cues[i];
                if (cue.offset_ms >= p.duration_ms || (i && cue.offset_ms < p.cues[i - 1].offset_ms) ||
                    cue.action > INT32_MAX)
                    return SC_INVALID;
                desc.events[i] = {cue.offset_ms, 1, int32_t(cue.action)};
            }
            resetPolling();
            polling_ = scene_core::sc_scene_start(&engine_, &desc, now) != 0;
            return polling_ ? SC_OK : SC_INVALID;
        }
        if (op == SC_SCENE_POLL && size == sizeof(sc_cue_batch)) {
            sc_cue_batch result{};
            result.next_ms = -1;
            if (polling_) {
                sc_scene_step_out out{};
                sc_scene_step(&engine_, now, &out);
                result.next_ms = out.next_delay_ms;
                result.count = out.event_count;
                for (unsigned i = 0; i < result.count; ++i)
                    result.actions[i] = out.events[i].payload;
                if (result.next_ms < 0)
                    resetPolling();
            }
            std::memcpy(data, &result, sizeof(result));
            return SC_OK;
        }
        return SC_INVALID;
    }
};
} // namespace stackchan::scene_host
