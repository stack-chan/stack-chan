#pragma once

#include "stackchan/audio_runtime.hpp"
#include "stackchan/avatar.hpp"
#include "stackchan/robot_io.hpp"
#include "stackchan/speech.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string_view>

namespace stackchan {
namespace motion { class Gaze; }
namespace input { class Port; }
namespace expression { class DrawerModel; class BalloonModel; }
namespace camera { class Port; }

enum class Theme { primary, secondary };
enum class Eye { left, right };

struct Animation {
    std::array<char, 40> name{};
    uint32_t startMs{};
    std::string_view key() const { return name.data(); }
};
struct MotionPose {
    float left, right, mouth, breath;
    expression::EyeGaze leftGaze, rightGaze;
    Emotion emotion;
    uint16_t primary, secondary;
};
struct VisualTrack;
struct Frame {
    std::shared_ptr<const VisualTrack> visual;
    uint16_t primary = 0xffff, secondary = 0;
    float leftEye = 1, rightEye = 1, mouth = 0;
    Emotion emotion = Emotion::neutral;
    expression::FaceDesign design = expression::FaceDesign::simple;
    expression::EyeGaze leftGaze{}, rightGaze{};
    bool faceMotionEnabled = true;
    std::shared_ptr<expression::Avatar> avatar;
    uint32_t avatarStart{};
    bool customMotion = false;
    float customBreath = 0;
    Animation hand, prop, effect;
    expression::HandPairState trackedHands;
    std::optional<expression::EffectRect> effectBounds;
};

struct SceneOverlay {
    std::shared_ptr<const VisualTrack> visual;
    std::optional<Emotion> emotion;
    std::optional<Animation> hand, prop, effect;
};

struct FrameTiming {
    uint32_t frames{};
    uint64_t elapsedUs{}, firstUs{}, lastUs{}, maxGapUs{};
};

class ExpressionState {
    mutable std::mutex mutex_;
    Frame frame_;
    SceneOverlay scene_;
    std::optional<MotionPose> motionPose_;
    std::atomic<uint32_t> renderedFrames_{};
    bool measuring_ = false;
    uint64_t windowStart_{};
    FrameTiming timing_{};
    static uint64_t nowUs() {
        using namespace std::chrono;
        return duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count();
    }
    bool select(Animation Frame::* layer, std::string_view name,
                std::optional<expression::EffectRect> bounds = {}) {
        Animation value;
        if (name.size() >= value.name.size() || name.find('\0') != name.npos) return false;
        std::copy(name.begin(), name.end(), value.name.begin());
        value.startMs = nowMs();
        std::lock_guard guard(mutex_);
        frame_.*layer = value;
        if (layer == &Frame::effect)
            frame_.effectBounds = bounds;
        return true;
    }

public:
    static uint32_t nowMs() {
        using namespace std::chrono;
        return static_cast<uint32_t>(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
    }
    void framePresented() {
        ++renderedFrames_;
        std::lock_guard guard(mutex_);
        if (!measuring_) return;
        const auto offset = nowUs() - windowStart_;
        if (timing_.frames) timing_.maxGapUs = std::max(timing_.maxGapUs, offset - timing_.lastUs);
        else timing_.firstUs = offset;
        timing_.lastUs = offset;
        ++timing_.frames;
    }
    void beginFrameWindow() {
        std::lock_guard guard(mutex_);
        timing_ = {};
        windowStart_ = nowUs();
        measuring_ = true;
    }
    bool endFrameWindow(FrameTiming& result) {
        std::lock_guard guard(mutex_);
        if (!measuring_) return false;
        measuring_ = false;
        timing_.elapsedUs = nowUs() - windowStart_;
        result = timing_;
        return true;
    }
    uint32_t renderedFrames() const { return renderedFrames_.load(); }
    void reset() {
        std::lock_guard guard(mutex_);
        frame_ = Frame{};
        scene_ = {};
        motionPose_.reset();
        measuring_ = false;
    }
    void setSceneOverlay(const SceneOverlay& scene) {
        std::lock_guard guard(mutex_);
        scene_ = scene;
    }
    // With composed=false, return only the base face (for the MOD face-motion callback).
    Frame snapshot(bool composed = true) const {
        std::lock_guard guard(mutex_);
        auto f=frame_;
        if (!composed)
            return f;
        if (f.faceMotionEnabled && motionPose_) {
            const auto& p=*motionPose_;
            f.leftEye=p.left; f.rightEye=p.right; f.mouth=p.mouth; f.customBreath=p.breath;
            f.leftGaze=p.leftGaze; f.rightGaze=p.rightGaze; f.emotion=p.emotion;
            f.primary=p.primary; f.secondary=p.secondary;
        }
        if (scene_.visual)
            f.visual = scene_.visual;
        if (scene_.emotion)
            f.emotion = *scene_.emotion;
        if (scene_.hand)
            f.hand = *scene_.hand;
        if (scene_.prop)
            f.prop = *scene_.prop;
        if (scene_.effect) {
            f.effect = *scene_.effect;
            f.effectBounds.reset();
        }
        return f;
    }
    void enableCustomMotion(bool enabled) {
        std::lock_guard guard(mutex_);
        frame_.customMotion=enabled;
        motionPose_.reset();
    }
    void applyMotion(MotionPose pose) { std::lock_guard guard(mutex_); motionPose_=pose; }
    void setVisual(std::shared_ptr<const VisualTrack> track) {
        std::lock_guard guard(mutex_);
        frame_.visual = std::move(track);
    }
    void setHandPose(expression::HandPairState hands) {
        std::lock_guard guard(mutex_);
        frame_.trackedHands = hands;
    }
    bool setHandAnimation(std::string_view key) { return select(&Frame::hand, key); }
    bool playHandProp(std::string_view key) { return select(&Frame::prop, key); }
    bool addEffect(std::string_view key) { return select(&Frame::effect, key); }
    bool addEffect(std::string_view key, expression::EffectRect bounds) {
        return bounds.valid() && expression::hasEmoticon(key) && select(&Frame::effect, key, bounds);
    }
    void removeEffect() { select(&Frame::effect, {}); }
    void setEmotion(Emotion emotion) { std::lock_guard guard(mutex_); frame_.emotion = emotion; }
    void setFace(expression::FaceDesign design) { std::lock_guard guard(mutex_); frame_.design = design; frame_.avatar.reset(); }
    void setAvatar(std::shared_ptr<expression::Avatar> avatar) {
        std::lock_guard guard(mutex_);
        frame_.design = expression::FaceDesign::simple;
        frame_.avatar = std::move(avatar);
        frame_.avatarStart = nowMs();
    }
    void unregisterAvatar(const std::shared_ptr<expression::Avatar>& avatar) {
        std::lock_guard guard(mutex_);
        if (frame_.avatar == avatar) frame_.avatar.reset();
    }
    void setFaceMotionEnabled(bool enabled) { std::lock_guard guard(mutex_); frame_.faceMotionEnabled = enabled; if (!enabled) motionPose_.reset(); }
    void setGaze(Eye eye, float x, float y) {
        if (!std::isfinite(x) || !std::isfinite(y)) return;
        std::lock_guard guard(mutex_);
        auto& gaze = eye == Eye::left ? frame_.leftGaze : frame_.rightGaze;
        gaze.x = std::clamp(x, -1.f, 1.f);
        gaze.y = std::clamp(y, -1.f, 1.f);
    }
    void setEyeOpen(Eye eye, float value) {
        if (!std::isfinite(value)) return;
        std::lock_guard guard(mutex_);
        (eye == Eye::left ? frame_.leftEye : frame_.rightEye) = std::clamp(value, 0.f, 1.f);
    }
    void setMouthOpen(float value) {
        if (!std::isfinite(value)) return;
        std::lock_guard guard(mutex_);
        frame_.mouth = std::clamp(value, 0.f, 1.f);
    }
    void setColor(Theme key, uint8_t r, uint8_t g, uint8_t b) {
        uint16_t color = (r >> 3) << 11 | (g >> 2) << 5 | (b >> 3);
        std::lock_guard guard(mutex_);
        (key == Theme::primary ? frame_.primary : frame_.secondary) = color;
    }
};

enum class NetworkState { connecting, connected, skipped, failed };
struct Connectivity { const std::atomic<NetworkState>& network; };
struct TouchInput { std::function<void()> onTouchEnded; };
struct Input { TouchInput touch; };
struct ConversationCapability {
    voice::Speaker speaker;
    voice::Status say(std::string_view kana) const { return speech::say(speaker, kana); }
};
struct Audio {
    voice::Microphone microphone;
    voice::Speaker speaker;
    voice::Status say(std::string_view kana) const { return speech::say(speaker, kana); }
};
struct StackchanContext {
    ExpressionState& ui;
    Audio audio;
    Connectivity connectivity;
    Input input{};
    robot_io::Motion* motion{};
    robot_io::ServoMaintenance* servoMaintenance{};
    robot_io::Lighting* lighting{};
    ConversationCapability conversation{audio.speaker};
    expression::DrawerModel* drawer{};
    expression::BalloonModel* balloon{};
    camera::Port* camera{};
    input::Port* inputDevices{};
    motion::Gaze* gaze{};
};

} // namespace stackchan
