#pragma once

#include <cstdint>
#include <optional>
#include <string_view>

namespace stackchan {
enum class Emotion { neutral, angry, sad, happy, sleepy, doubtful, cold, hot };
}

namespace stackchan::expression {

struct Surface {
    uint16_t *pixels;
    int width, height, stride;
    int originX = 0, originY = 0;
};

struct Point {
    int16_t x, y;
};
struct EffectRect {
    int16_t left, top, width, height;
    bool valid() const {
        return left >= 0 && top >= 0 && width > 0 && height > 0 && int(left) + width <= 320 &&
               int(top) + height <= 240;
    }
};
bool hasEmoticon(std::string_view name);
bool drawEmoticon(Surface, std::string_view name, uint32_t elapsedMs, uint16_t primary,
                  std::optional<EffectRect>);
struct Palette {
    uint16_t primary = 0xffff, secondary = 0;
};
enum class HandShape : uint8_t { fist, point, peace, open, sideOpen };
struct HandState {
    HandShape shape;
    Point position;
    float rotation; // Clockwise radians.
};
struct HandPairState {
    std::optional<HandState> left, right;
};

struct EyeGaze {
    float x = 0, y = 0;
};
struct FaceMotion {
    EyeGaze left, right;
    int16_t breathOffset = 0;
};
void drawFace(Surface, Emotion, float leftOpen, float rightOpen, float mouthOpen, Palette = {},
              FaceMotion = {});
enum class FaceDesign { simple, small, dog, image, jitome, sunglasses, relaxed, imageAvatar };
std::optional<FaceDesign> faceDesign(std::string_view key);
void drawFaceDesign(Surface, FaceDesign, Emotion, float leftOpen, float rightOpen, float mouthOpen,
                    Palette = {}, FaceMotion = {});
bool drawDrawerIcon(Surface, std::string_view name, Point topLeft, bool enabled = true);
bool hasDrawerIcon(std::string_view name);
bool drawDrawerIcon(Surface, std::string_view name, Point topLeft, bool enabled, uint16_t ink);

void drawHandPose(Surface, const HandPairState &, Palette = {});
bool drawHandAnimation(Surface, std::string_view name, uint32_t elapsedMs, Palette = {});
bool drawHandProp(Surface, std::string_view name, uint32_t elapsedMs, Palette = {},
                  std::optional<Point> position = {});
bool drawEmoticon(Surface, std::string_view name, uint32_t elapsedMs, uint16_t primary = 0xffff);

} // namespace stackchan::expression
