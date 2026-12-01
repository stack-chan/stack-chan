#pragma once
#include <stackchan/preferences.hpp>

#include "registration_qr.hpp"

namespace hub {
class Platform {
    using Text = stackchan::Text;
    stackchan::PreferenceBuffer<256> base_;
    stackchan::PreferenceBuffer<128> hardware_;
    stackchan::MainScreenHandle screen_;
    stackchan::MainSprite<60, 60> tile_;
    stackchan::MainCanvas<65> frame_;
    qr::Encoder qr_;
    enum class Draw : uint8_t { idle, prepare, parity, tiles };
    Draw draw_ = Draw::idle;
    unsigned slot_{}, row_{};

    template <size_t N> bool read(Text key, stackchan::PreferenceBuffer<N>& buffer) {
        return stackchan::Preference::get("stackchanAI", key, buffer).isOk() &&
               buffer.header.kind == SC_PREF_TEXT && buffer.header.length && buffer.header.length < N;
    }

  public:
    bool load() {
        if (!read("baseUrl", base_) || !read("hardwareId", hardware_))
            return false;
        for (unsigned i = 0; i < hardware_.header.length; ++i) {
            auto& c = hardware_.data[i];
            if (c >= 'A' && c <= 'Z')
                c += 'a' - 'A';
            if (c <= ' ' || c >= 127)
                return false;
        }
        while (base_.header.length && base_.data[base_.header.length - 1] == '/')
            --base_.header.length;
        return base_.header.length > 0;
    }
    Text origin() const { return base_.text(); }
    Text hardwareId() const { return hardware_.text(); }

    bool drawing() const { return draw_ != Draw::idle; }
    void beginRegistration(Text uri) {
        hideRegistration();
        if (!uri.size || uri.size > 256)
            return;
        draw_ = Draw::prepare;
    }
    bool drawRegistration(Text uri, Text userCode) {
        if (draw_ == Draw::prepare) {
            qr_.begin(uri.data, uri.size);
            slot_ = row_ = 0;
            draw_ = Draw::parity;
            return true;
        }
        if (draw_ == Draw::parity) {
            if (!qr_.advanceParity())
                return true;
            auto screen = stackchan::UI{}.setMain({});
            if (screen.isErr())
                return false;
            screen_ = screen.value();
            frame_.canvas.clear(1, 0xffff);
            draw_ = Draw::tiles;
            return true;
        }
        unsigned left = (slot_ & 1) * 60, top = (slot_ >> 1) * 60;
        unsigned stop = row_ + 4;
        for (; row_ < stop; ++row_) {
            unsigned y = qr_.coordinate(top + row_);
            auto* pixels = tile_.sprite.pixels + row_ * 60;
            if (row_ && y == qr_.coordinate(top + row_ - 1)) {
                stackchan::detail::copy(pixels, pixels - 60, 60 * sizeof(*pixels));
                continue;
            }
            for (unsigned i = 0; i < 60; ++i) {
                unsigned x = qr_.coordinate(left + i);
                pixels[i] = x != 255 && y != 255 && qr_.dark(x, y) ? 0 : 0xffff;
            }
        }
        if (row_ < 60)
            return true;
        tile_.sprite.header = {1, uint8_t(slot_), 0, 60, 60, 0xf81f};
        if (screen_.setSprite(tile_).isErr())
            return false;
        frame_.canvas.sprite(slot_, 100 + left, 20 + top, 60, 60);
        row_ = 0;
        if (++slot_ != 4)
            return true;
        draw_ = Draw::idle;
        return userCode.size <= 38 &&
               frame_.canvas.label(160 - int(userCode.size) * 4, 168, userCode, 0).isOk() &&
               screen_.present(frame_).isOk();
    }
    void hideRegistration() {
        draw_ = Draw::idle;
        if (screen_.session)
            screen_.close();
        screen_ = {};
    }
};
} // namespace hub
