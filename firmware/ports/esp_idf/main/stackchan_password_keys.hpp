#pragma once
#include "stackchan_password_icons.hpp"
#include "stackchan_widget_font.hpp"
#include "stackchan/round_rect.hpp"
#include <shapoco/gfx2d/graphics2d.hpp>
#include <algorithm>
#include <chrono>
#include <cmath>

namespace stackchan::widgets {
class PasswordKeys {
    using Clock = std::chrono::steady_clock;
    static constexpr unsigned special = 29, none = 34;
    static constexpr int fieldHeight = 24;
    inline static constexpr char maps[3][30]{
        "qwertyuiopasdfghjklzxcvbnm',.",
        "QWERTYUIOPASDFGHJKLZXCVBNM\"<>",
        "1234567890#$%&*()_@!?/\\;:=+-\""
    };
    struct Key {
        int16_t x, y, w, h;
    } keys_[34]{};
    int width_{}, height_{};
    unsigned pressed_ = none;
    char text_[65]{};
    unsigned size_{};
    bool dirty_{}, changed_{}, down_{};
    int mode_{}, zoom_{}, shift_[2]{};
    bool expanding_{}, moving_{}, exposed_{};
    Clock::time_point start_{}, hide_{};
    enum class Slide : uint8_t { entering, visible, leaving, hidden };
    Slide slide_ = Slide::hidden;
    int time_{};
    Clock::time_point slideStart_{};

    void wipe() {
        volatile char* bytes = text_;
        for (unsigned i = 0; i < sizeof(text_); ++i)
            bytes[i] = 0;
        size_ = 0;
    }

    void layout() {
        const int w = width_, h = height_ - fieldHeight;
        auto put = [&](unsigned i, int x, int y, int width) {
            const unsigned row = i < 10 ? 0 : i < 19 ? 1 : i < 29 ? 2 : 3;
            const int offset = rowOffset(row, time_, h);
            keys_[i] = {int16_t(x * w / 320), int16_t(fieldHeight + offset + y * h / 164),
                        int16_t((x + width) * w / 320 - x * w / 320),
                        int16_t((y + 36) * h / 164 - y * h / 164)};
        };
        unsigned i = 0;
        const int keyWidth = 28 + 2 * zoom_;
        for (int row = 0; row < 3; ++row) {
            int left = (row == 1 ? 22 : 6) + int(std::floor(shift_[row == 1] * zoom_ / 6.0));
            for (int col = 0; col < (row == 1 ? 9 : 10); ++col)
                put(i++, left + col * (keyWidth + 3), 4 + 40 * row, keyWidth);
        }
        constexpr int offsets[]{6, 49, 102, 230, 273}, widths[]{40, 50, 125, 40, 40};
        for (unsigned j = 0; j < 5; ++j)
            put(i++, offsets[j], 124, widths[j]);
        dirty_ = true;
    }
    unsigned hit(int x, int y) const {
        if (x < 0 || x >= width_ || y < fieldHeight || y >= height_)
            return none;
        for (unsigned i = 0; i < none; ++i) {
            const auto& k = keys_[i];
            if (x >= k.x && x < k.x + k.w && y >= k.y && y < k.y + k.h)
                return i;
        }
        return none;
    }
    void zoom(bool expand) {
        moving_ = true;
        expanding_ = expand;
        start_ = Clock::now();
    }
    void anchor(unsigned id, int x) {
        x = x * 320 / width_;
        const bool middle = id >= 10 && id < 19;
        const int left = middle ? 22 : 6;
        auto offset = [&](double p) { return -int(std::floor(12 * (p - left) / 31)); };
        double anchor = x, second = x;
        if (!middle && x - left < 59) {
            anchor = x - left < 45 ? 0 : 29 - std::pow(1 - (x - left - 59) / 14.0, 2) + 1;
        } else if (!middle && x - left > 262) {
            anchor = left + 307;
            second = anchor - 28;
        } else if (!middle && 262 - (x - left) < 14) {
            const double t = (28 - (262 - (x - left))) / 28.0;
            anchor = 307 * (1 - (1 - t) * (1 - t)) + 1;
        } else if (middle && x - left - 1 < 14) {
            anchor = left;
        } else if (middle && 276 - (x - left - 1) < 14) {
            anchor = x - left > 276 ? 335 : 319 + left;
            second = left + 276;
        }
        shift_[0] = offset(anchor);
        shift_[1] = offset(second == x ? anchor : second);
    }
    uint16_t fill(unsigned id) const {
        const bool on = (id == special && mode_ == 1) || (id == special + 1 && mode_ == 2);
        if (on)
            return 0x75e5;
        if (pressed_ == id && (id < special || id == special + 2 || id == special + 3))
            return 0x9516;
        return id < special || id == special + 2 ? 0xdedb : 0x9cd3;
    }

  public:
    static int rowOffset(unsigned row, int time, int height) {
        int result = 0;
        for (unsigned i = 0; i <= row; ++i) {
            const int remaining = std::clamp(220 - time + int(i) * 250, 0, 220);
            result += height * remaining * remaining / (220 * 220);
        }
        return result;
    }
    ~PasswordKeys() { wipe(); }
    void mount(int width, int height) {
        wipe();
        width_ = width;
        height_ = height;
        slideStart_ = Clock::now();
        slide_ = Slide::entering;
        time_ = mode_ = zoom_ = 0;
        pressed_ = none;
        down_ = moving_ = exposed_ = changed_ = false;
        layout();
    }
    const char* text() const { return text_; }
    bool changed() const { return changed_; }
    bool pointer(bool down, int x, int y, bool enabled) {
        changed_ = false;
        const auto id = enabled && !moving_ && slide_ == Slide::visible ? hit(x, y) : none;
        const bool begin = down && !down_;
        down_ = down;
        if (begin && id < special && !zoom_) {
            anchor(id, x);
            zoom(true);
            return false;
        }
        const auto previous = pressed_;
        pressed_ = down && (begin || previous == id) ? id : none;
        dirty_ |= previous != pressed_;
        if (down || id == none || previous != id)
            return false;
        if (id == special || id == special + 1) {
            const int mode = id == special ? 1 : 2;
            mode_ = mode_ == mode ? 0 : mode;
        } else if (id == special + 4) {
            if (!zoom_)
                return true;
            zoom(false);
        } else if (id == special + 3) {
            if (size_) {
                text_[--size_] = 0;
                changed_ = true;
            }
            exposed_ = false;
        } else {
            if (size_ < sizeof(text_) - 1) {
                text_[size_++] = id < special ? maps[mode_][id] : ' ';
                changed_ = exposed_ = true;
                hide_ = Clock::now() + std::chrono::milliseconds(500);
            }
            if (id < special)
                zoom(false);
        }
        return false;
    }

    void draw(expression::Surface s, int x, int y) const {
        namespace gfx = shapoco::gfx2d;
        gfx::Graphics2D g(gfx::makeSurface(gfx::PixelFormat::RGB565, s.width, s.height, s.pixels,
                                          s.stride * sizeof(uint16_t)));
        auto rect = [&](int l, int t, int w, int h, uint16_t ink) {
            g.fillRect(l - s.originX, t - s.originY, w, h, gfx::rgb565ToColor(ink));
        };
        if (slide_ == Slide::visible && y < s.originY + s.height && y + 20 > s.originY) {
            rect(x + 12, y, width_ - 24, 20, 0xffff);
            char mask[65]{};
            std::fill_n(mask, size_, '*');
            if (exposed_ && size_)
                mask[size_ - 1] = text_[size_ - 1];
            const int skip = std::max(0, int(size_) - std::max(0, (width_ - 24) / 8));
            drawText(s, x + 12, y, width_ - 24, 20, mask + skip, 0, Font::widget, true);
        }
        rect(x, y + fieldHeight, width_, height_ - fieldHeight, 0x5acb);
        auto put = [&](int px, int py, uint16_t c) {
            g.setPixel(px - s.originX, py - s.originY, gfx::rgb565ToColor(c));
        };
        for (unsigned i = 0; i < none; ++i) {
            const auto& k = keys_[i];
            const int l = x + k.x, t = y + k.y, r = l + k.w - 1, b = t + k.h - 1;
            if (t >= s.originY + s.height || b < s.originY || l >= s.originX + s.width || r < s.originX)
                continue;
            const uint16_t color = fill(i);
            rect(l, t, k.w, k.h, color);
            if (i < special)
                drawText(s, l, t, k.w, k.h, {maps[mode_] + i, 1}, 0);
            if (i == special + 4 && !zoom_)
                drawText(s, l, t, k.w, k.h, "OK", 0xffff);
            constexpr unsigned corner[3][3] = {{0, 17, 29}, {17, 31, 31}, {29, 31, 31}};
            for (int y = 0; y < 3; ++y)
                for (int x = 0; x < 3; ++x) {
                    auto v = graphics::blendCorner(0x5acb, color, corner[y][x]);
                    put(l + x, t + y, v);
                    put(r - x, t + y, v);
                    put(l + x, b - y, v);
                    put(r - x, b - y, v);
                }
            if (i < special || i == special + 2 || (i == special + 4 && !zoom_))
                continue;
            int u = 0, w = 14, dx = 14, dy = 8;
            if (i == special + 1) {
                u = 26;
                w = 32;
                dx = (r - l + 1) / 2 - 16;
            }
            if (i == special + 3) {
                u = 14;
                w = 13;
                dx = (r - l + 1) / 2 - 7;
            }
            if (i == special + 4) {
                u = 58;
                w = 32;
                dx = (r - l + 1) / 2 - 17;
                dy = 10;
            }
            for (int y = std::max<int>(0, s.originY - t - dy); y < std::min<int>(20, s.originY + s.height - t - dy); ++y)
                for (int x = 0; x < w; ++x) {
                    const unsigned a4 = password_icons::alpha(u + x, y);
                    put(l + dx + x, t + dy + y, graphics::blendCorner(color, 0xffff, a4 * 2 + (a4 >> 3)));
                }
        }
    }

    void dismiss() {
        if (slide_ == Slide::hidden || slide_ == Slide::leaving)
            return;
        slideStart_ = Clock::now() - std::chrono::milliseconds(970 - time_);
        slide_ = Slide::leaving;
        wipe();
        dirty_ = true;
        exposed_ = false;
    }
    bool dismissed() const { return slide_ == Slide::hidden; }
    bool tick() {
        const auto now = Clock::now();
        if (slide_ == Slide::entering || slide_ == Slide::leaving) {
            const int elapsed = std::min<int>(
                970, std::chrono::duration_cast<std::chrono::milliseconds>(now - slideStart_).count());
            int time = slide_ == Slide::entering ? elapsed : 970 - elapsed;
            if (time_ != time) {
                time_ = time;
                layout();
            }
            if (elapsed == 970) {
                slide_ = slide_ == Slide::entering ? Slide::visible : Slide::hidden;
                dirty_ = true;
            }
        }
        if (exposed_ && now >= hide_) {
            dirty_ = true;
            exposed_ = false;
        }
        if (moving_)
            updateZoom(now);
        const bool dirty = dirty_;
        dirty_ = false;
        return dirty;
    }

  private:
    void updateZoom(Clock::time_point now) {
        const int step = std::min<int>(
            6, std::chrono::duration_cast<std::chrono::milliseconds>(now - start_).count() / 33);
        const int next = expanding_ ? step : 6 - step;
        if (zoom_ != next) {
            zoom_ = next;
            layout();
        }
        if (step == 6) {
            moving_ = false;
            dirty_ = true;
        }
    }
};
} // namespace stackchan::widgets
