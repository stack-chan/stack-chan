#pragma once
#include <stackchan/preferences.hpp>

// Project Nayuki QR Code generator v1.8.0, commit 720f62bddb7226106071d4728c292cb1df519ceb.
// The freestanding guest uses its own memory functions in place of libc.
#include "platform_qrcodegen.inc"
#undef strlen
#undef strchr
#undef abs
#undef labs
#undef assert
#undef testable

namespace hub {
class Platform {
    using Text = stackchan::Text;
    stackchan::PreferenceBuffer<256> base_;
    stackchan::PreferenceBuffer<128> hardware_;
    stackchan::MainScreenHandle screen_;
    stackchan::MainSprite<60, 60> tile_;
    stackchan::MainCanvas<65> frame_;
    uint8_t data_[qrcodegen_BUFFER_LEN_FOR_VERSION(10)];
    uint8_t qr_[sizeof(data_)];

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

    bool showRegistration(Text uri, Text userCode) {
        if (!uri.data || !uri.size || uri.size > sizeof(data_) || userCode.size > 64)
            return false;
        stackchan::detail::copy(data_, uri.data, uri.size);
        if (!qrcodegen_encodeBinary(data_, uri.size, qr_, qrcodegen_Ecc_LOW, 1, 10, qrcodegen_Mask_AUTO,
                                    true))
            return false;
        hideRegistration();
        auto screen = stackchan::UI{}.setMain({});
        if (screen.isErr())
            return false;
        screen_ = screen.value();
        const int modules = qrcodegen_getSize(qr_);
        const int scale = 120 / modules;
        const int offset = (120 - modules * scale) / 2;
        frame_.canvas.clear(1, 0xffff);
        for (int slot = 0; slot < 4; ++slot) {
            int left = slot % 2 * 60, top = slot / 2 * 60;
            tile_.sprite.header = {1, uint8_t(slot), 0, 60, 60, 0xf81f};
            for (int y = 0; y < 60; ++y) {
                for (int x = 0; x < 60; ++x) {
                    int px = x + left - offset, py = y + top - offset;
                    bool dark = px >= 0 && py >= 0 && qrcodegen_getModule(qr_, px / scale, py / scale);
                    tile_.sprite.pixels[y * 60 + x] = dark ? 0 : 0xffff;
                }
            }
            if (screen_.setSprite(tile_).isErr()) {
                hideRegistration();
                return false;
            }
            frame_.canvas.sprite(slot, 100 + left, 20 + top, 60, 60);
        }
        if (userCode.size > 38 ||
            frame_.canvas.label(160 - int(userCode.size) * 4, 168, userCode, 0).isErr() ||
            screen_.present(frame_).isErr()) {
            hideRegistration();
            return false;
        }
        return true;
    }
    void hideRegistration() {
        if (screen_.session)
            screen_.close();
        screen_ = {};
    }
};
} // namespace hub
