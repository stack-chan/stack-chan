#pragma once
#include "../../../libraries/shapoui/dirty_region.hpp"
#include "../../../libraries/shapoui/component_tree.hpp"
#include "../components/expression/face_parts.hpp"

namespace stackchan::views {

// A fixed subtree under MainView's Face layer. Slots stay stable when hands
// disappear: Projection can then invalidate the old bounds of just that hand.
class AvatarComponents {
  public:
    struct State {
        float left, right, mouth;
        expression::FaceMotion motion;
        Emotion emotion;
        expression::Palette palette;
    };

  private:
    enum Slot { LeftEye, RightEye, Lip, AnimatedLeft, AnimatedRight, TrackedLeft, TrackedRight, Count };
    struct Part : shapoui::Component {
        enum Kind { Eye, Mouth, Hand } kind;
        int sprite = -1;
        bool changed = false;
    };
    shapoui::ComponentTree<Count, Part> tree_;
    shapoui::Projection<Count> projection_;
    State state_{};

    void eye(Slot slot, int x, int y, float open, expression::EyeGaze gaze, Emotion emotion) {
        const bool left = slot == LeftEye;
        const auto old = left ? state_.motion.left : state_.motion.right;
        // Eight pixels of radius plus two of gaze travel on each side.
        const bool changed = state_.emotion != emotion || (left ? state_.left : state_.right) != open ||
                             old.x != gaze.x || old.y != gaze.y;
        tree_.append({{0, {int16_t(x - 10), int16_t(y - 10), 20, 20}}, Part::Eye, -1, changed});
    }

    void mouth(float open, int offset) {
        const auto r = expression::mouthBounds(160, 148 + offset, open, 50, 90, 8, 58);
        // Identical rounded geometry is identical ink.
        tree_.append({{0, {r.left, r.top, r.width, r.height}}, Part::Mouth});
    }

    void hand(Slot slot, const std::optional<expression::HandState>& pose, bool left) {
        const int sprite = pose ? expression::handSprite(*pose, left) : -1;
        sui_rect box{};
        if (sprite >= 0) {
            const int x = pose->position.x - 44, y = pose->position.y - 44;
            if (x > -88 && x < 320 && y > -88 && y < 240)
                box = {int16_t(x), int16_t(y), 88, 88};
        }
        const bool changed = tree_.nodes[slot].sprite != sprite;
        tree_.append({{0, box}, Part::Hand, sprite, changed});
    }

  public:
    void update(State next, std::string_view animation, uint32_t ms,
                const expression::HandPairState& tracked, shapoui::DirtyRegion<>& damage) {
        tree_.count = 0;
        const int offset = next.motion.breathOffset;
        eye(LeftEye, 90, 93 + offset, next.left, next.motion.left, next.emotion);
        eye(RightEye, 230, 96 + offset, next.right, next.motion.right, next.emotion);
        mouth(next.mouth, offset);
        const auto poses = expression::sampleHands(animation, ms);
        hand(AnimatedLeft, poses.left, true);
        hand(AnimatedRight, poses.right, false);
        hand(TrackedLeft, tracked.left, true);
        hand(TrackedRight, tracked.right, false);
        state_ = next;
        projection_.dirty = {};
        projection_.layout(damage.viewport, tree_.count, [&](unsigned i) {
            const auto& n = tree_.nodes[i];
            return shapoui::Node{n.parent, {n.bounds.x,n.bounds.y,n.bounds.width,n.bounds.height}, n.changed};
        }, [&](shapoui::Rect from, shapoui::Rect to) { damage.moved(from,to); });
    }

    void draw(expression::Surface dst) const {
        projection_.paint({dst.pixels,dst.width,dst.height,dst.stride,dst.originX,dst.originY},
                          [&](unsigned i, shapoui::Band b, shapoui::Rect r) {
            const auto& part = tree_.nodes[i];
            const bool left = i == LeftEye;
            expression::Surface s{b.pixels,b.width,b.height,b.stride,b.originX,b.originY};
            switch (part.kind) {
            case Part::Eye:
                expression::drawFaceEye(s, r.x+10, r.y+10, 8, left, state_.emotion,
                                        left ? state_.left : state_.right,
                                        left ? state_.motion.left : state_.motion.right, state_.palette.primary);
                break;
            case Part::Mouth:
                b.fill(r, state_.palette.primary);
                break;
            case Part::Hand:
                expression::drawHandSprite(s, part.sprite, r.x, r.y, state_.palette);
                break;
            }
        });
    }
};
} // namespace stackchan::views
