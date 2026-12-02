#pragma once
#include "stackchan/hand_pose_abi.h"
#include "stackchan/json_view.hpp"
namespace tracking {
using stackchan::JsonView;
struct Update {
    float yaw{}, pitch{};
    int emotion = -1;
    bool hasHands{}, hasParts{};
    sc_hand_pair hands{};
    float leftEye{}, rightEye{}, mouth{};
};
inline float clamp(float n, float low, float high) {
    return n < low ? low : n > high ? high : n;
}
inline bool integer(JsonView v, int low, int high, int& out) {
    float n{};
    if (!v.number(n) || n < low || n > high || int(n) != n)
        return false;
    out = int(n);
    return true;
}
inline sc_hand_pose hand(float x, float y, int shape, int rotation, bool relative) {
    auto pixel = [](float value, int low, int high) { return int16_t(clamp(value + .5f, low, high)); };
    return {pixel(relative ? 160 + x * 200 : 44 + x * 232, 44, 276),
            pixel(relative ? 120 + y * 120 : 44 + y * 152, 44, 196),
            uint8_t(shape),
            uint8_t(rotation),
            1,
            0};
}
struct Legacy {
    enum Scope : uint8_t { root = 1, face, hands, left, right, ignored };
    unsigned present{}, faceFields{}, sides{}, handFields[2]{};
    float x[2]{}, y[2]{};
    int shape[2]{};
    Update& out;
    unsigned enter(unsigned parent, JsonView key, bool object) {
        if (parent == 0)
            return object ? root : 0;
        if (parent == root) {
            if (key.equals("\"face\"")) {
                present |= 2;
                return object ? face : 0;
            }
            if (key.equals("\"hands\"")) {
                present |= 4;
                out.hasHands = true;
                return object ? hands : 0;
            }
            if (key.equals("\"version\""))
                return 0;
        } else if (parent == hands) {
            if (key.equals("\"left\"")) {
                sides |= 1;
                return object ? left : 0;
            }
            if (key.equals("\"right\"")) {
                sides |= 2;
                return object ? right : 0;
            }
        }
        return ignored;
    }
    bool scalar(unsigned parent, JsonView key, JsonView value) {
        if (parent == root) {
            if (key.equals("\"version\"")) {
                int n{};
                present |= 1;
                return integer(value, 1, 1, n);
            }
            if (key.equals("\"face\"")) {
                present |= 2;
                out.emotion = 0;
                return value.equals("null");
            }
            if (key.equals("\"hands\""))
                return false;
        } else if (parent == face) {
            if (key.equals("\"yaw\"")) {
                faceFields |= 1;
                return value.number(out.yaw);
            }
            if (key.equals("\"pitch\"")) {
                faceFields |= 2;
                return value.number(out.pitch);
            }
            if (key.equals("\"emotion\"")) {
                faceFields |= 4;
                if (value.equals("\"happy\"")) {
                    out.emotion = 3;
                    return true;
                }
                out.emotion = 0;
                return value.equals("\"neutral\"");
            }
        } else if (parent == hands) {
            if (key.equals("\"left\"")) {
                sides |= 1;
                out.hands.left = {};
                return value.equals("null");
            }
            if (key.equals("\"right\"")) {
                sides |= 2;
                out.hands.right = {};
                return value.equals("null");
            }
        } else if (parent == left || parent == right) {
            unsigned i = parent - left;
            if (key.equals("\"x\"")) {
                handFields[i] |= 1;
                return value.number(x[i]);
            }
            if (key.equals("\"y\"")) {
                handFields[i] |= 2;
                return value.number(y[i]);
            }
            if (key.equals("\"fingerCount\"")) {
                handFields[i] |= 4;
                return integer(value, 0, 3, shape[i]);
            }
        }
        return true;
    }
    bool leave(unsigned scope) {
        if (scope == root)
            return present == 7;
        if (scope == hands)
            return sides == 3;
        if (scope == face) {
            out.yaw = clamp(out.yaw, -.75f, .75f);
            out.pitch = clamp(out.pitch, -1.5707963f, 1.5707963f);
            return faceFields == 7;
        }
        if (scope == left || scope == right) {
            unsigned i = scope - left;
            if (handFields[i] != 7)
                return false;
            (scope == left ? out.hands.left : out.hands.right) =
                hand(clamp(x[i], 0, 1), clamp(y[i], 0, 1), shape[i], 0, false);
        }
        return true;
    }
};
class Compact {
    JsonView fields[16]{};
    unsigned used{}, at{};
    JsonView next() { return at < used ? fields[at++] : JsonView{}; }
    bool take(int low, int high, int& n) { return integer(next(), low, high, n); }
    bool decodeHand(int version, sc_hand_pose& out) {
        int x{}, y{}, shape{}, variant{};
        bool relative = version >= 3;
        int missing = relative ? -129 : -1, limit = relative ? 128 : 255;
        if (!take(missing, limit, x))
            return false;
        if (x == missing)
            return true;
        if (!take(relative ? -128 : 0, limit, y) || !take(0, 3, shape) || (relative && !take(0, 7, variant)))
            return false;
        float scale = relative ? 64.f : 255.f;
        out = hand(x / scale, y / scale, shape, variant, relative);
        return true;
    }

  public:
    bool read(JsonView data, Update& out) {
        if (!data.elements([&](JsonView v) {
                if (used == 16)
                    return false;
                fields[used++] = v;
                return true;
            }))
            return false;
        int version{}, flags{};
        if (!take(2, 4, version) || !take(0, version == 4 ? 7 : 3, flags))
            return false;
        auto yaw = next(), pitch = next();
        if (!(yaw.equals("null") && pitch.equals("null"))) {
            int y{}, p{};
            if (!integer(yaw, -750, 750, y) || !integer(pitch, -1571, 1571, p))
                return false;
            out.yaw = y / 1000.f;
            out.pitch = p / 1000.f;
        }
        if (flags & 1) {
            int mood{};
            if (!take(0, 1, mood))
                return false;
            out.emotion = mood ? 3 : 0;
        }
        if (flags & 2) {
            out.hasHands = true;
            if (!decodeHand(version, out.hands.left) || !decodeHand(version, out.hands.right))
                return false;
        }
        if (flags & 4) {
            int l{}, r{}, mouth{};
            if (!take(0, 255, l) || !take(0, 255, r) || !take(0, 255, mouth))
                return false;
            out.hasParts = true;
            out.leftEye = l / 255.f;
            out.rightEye = r / 255.f;
            out.mouth = mouth / 255.f;
        }
        return used == at;
    }
};
inline bool parse(const char* s, unsigned n, Update& out) {
    if (n > 512)
        return false;
    while (n && (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n')) {
        ++s;
        --n;
    }
    if (n && *s == '{') {
        Legacy receiver{.out = out};
        return JsonView::visitObject(s, n, receiver);
    }
    if (n > 160)
        return false;
    auto data = JsonView::parse(s, n);
    return data.valid() && Compact{}.read(data, out);
}
} // namespace tracking
