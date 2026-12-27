#pragma once

#include <stddef.h>
#include <stdint.h>

#include "mod_scene.hpp"
#include "stackchan/context.hpp"
#include "stackchan/scene_abi.h"
#include <array>
#include <optional>

class InstalledScene : private stackchan::scene_host::ModScene {
  public:
    explicit InstalledScene(stackchan::StackchanContext& context) : context_(context) {}
    int32_t compatibility(uint32_t op, void* data, uint32_t size, int64_t now);
    ~InstalledScene();
    int32_t start(struct sc_scene_start& request, uint32_t owner, uint32_t directResources = 0,
                  std::shared_ptr<stackchan::VisualTrack> visual = {});
    bool cancel(uint32_t id, uint32_t owner);
    void release(uint32_t owner);
    void tick(int64_t now);
    std::optional<sc_scene_notice> next();
    int32_t delay() const { return delay_; }
    // Cancellation frees the scene slot before the next tick releases its hardware.
    bool ownsNeck() const { return temporary_; }
    bool ownsLight() const { return light_ || active(SC_SCENE_WIRE_LIGHT); }

  private:
    bool active(uint32_t mask) const;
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
    scene_core::sc_scene_step_out out_{};
    std::array<Entry, scene_core::SC_SCENE_MAX_ACTIVE> entries_{};
    uint8_t marker_{}, terminal_{};
    int32_t delay_{-1};
    bool temporary_{}, light_{}, sampleMotion_{};
    std::array<uint8_t, 3> rgb_{};
    stackchan::robot_io::Rotation pose_{};
    std::array<uint32_t, 3> sampled_{};
};
