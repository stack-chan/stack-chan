#pragma once
#include "../../../runtime/visual_track.hpp"
#include "stackchan/expression.hpp"
#include <string_view>
#include "../../../libraries/shapoui/shapoui.hpp"

namespace stackchan::avatar3d {
int reactionScene(std::string_view hand, std::string_view prop);
int effectScene(std::string_view key);
struct Input {
    int scene;
    uint32_t revision;
    uint32_t now;
    Emotion emotion;
    float left, right, mouth;
    bool speaking;
    expression::FaceMotion motion;
    expression::Palette palette;
    bool turn = false;
    int reaction = -1;
    expression::HandPairState tracked{};
    int effect = -1;
    uint32_t effectStart = 0;
    const VisualTrack* visual = nullptr;
    int64_t clockMs = 0;
};
struct Touch {
    int count, x, y, x2, y2;
};

// One owner, the display task. Prepare once, then composite into each LCD band.
class Renderer {
    struct Frame;
    Frame* frame = nullptr;
    uint32_t failedRevision = 0;

  public:
    Renderer() = default;
    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;
    ~Renderer();
    bool prepare(const Input&, Touch);
    void draw(expression::Surface) const;
    // Screen coordinates for the most recent successful prepare. Empty on reuse.
    shapoui::Rect damage() const;
    size_t storage() const;
};
} // namespace stackchan::avatar3d
