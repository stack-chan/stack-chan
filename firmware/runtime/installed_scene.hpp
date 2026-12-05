#pragma once

#include <stddef.h>
#include <stdint.h>

namespace scene_core {
#include "scene/scene.h"
}
#include "stackchan/context.hpp"
#include "stackchan/scene_abi.h"
#include <array>
#include <optional>

class InstalledScene {
  public:
    explicit InstalledScene(stackchan::StackchanContext& context) : context_(context) {
        sc_scene_init(&engine_);
    }
    ~InstalledScene();
    int32_t start(struct sc_scene_start& request, uint32_t owner, uint32_t directResources = 0);
    bool cancel(uint32_t id, uint32_t owner);
    void release(uint32_t owner);
    void tick(int64_t now);
    std::optional<sc_scene_notice> next();
    int32_t delay() const { return delay_; }
    bool owns(uint32_t mask) const;

  private:
    struct Entry {
        uint32_t id{};
        uint8_t lane{};
        bool neck{};
        std::array<sc_scene_wire_marker, SC_SCENE_WIRE_MARKERS> cues{};
        stackchan::SceneOverlay overlay;
    };
    Entry* find(uint32_t id);
    void refreshOverlay();
    void refreshMotion();
    void refreshLight();
    void stopMotion(bool cancelled = true);
    stackchan::StackchanContext& context_;
    scene_core::sc_scene_engine engine_{};
    scene_core::sc_scene_step_out out_{};
    std::array<Entry, scene_core::SC_SCENE_MAX_ACTIVE> entries_{};
    uint8_t marker_{}, terminal_{};
    int32_t delay_{-1};
    bool temporary_{}, light_{}, sampleMotion_{};
    std::array<uint8_t, 3> rgb_{};
    stackchan::robot_io::Rotation pose_{};
    std::array<uint32_t, 3> sampled_{};
};
