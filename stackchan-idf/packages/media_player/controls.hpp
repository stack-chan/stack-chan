#pragma once
#include "messages.hpp"
#include "stackchan/preferences.hpp"
#include "stackchan/volume.hpp"

namespace media_suite {
using namespace stackchan;
constexpr uint16_t volumeAction = 1;
constexpr uint16_t lookAction = 2;
constexpr int levels[]{100, 50, 25, 0};
constexpr Text levelKeys[]{"media.large", "media.medium", "media.small", "media.mute"};
constexpr Text levelValues[]{"1", "0.5", "0.25", "0"};

template <size_t N> bool copyLabel(char (&out)[N], Text value) {
    if (value.size >= N)
        return false;
    detail::copy(out, value.data, value.size);
    out[value.size] = 0;
    return true;
}
bool same(Text a, Text b) {
    return a.size == b.size && !__builtin_memcmp(a.data, b.data, a.size);
}

class Controls {
    DrawerChoices<4> choices_{{{volumeAction, "media:volume", {}, {}}, SC_DRAWER_CHOICE, 0, 4, {}}, {}};
    uint64_t nextLookUs_{};
    uint32_t seed_ = 0x2d760ad5;

    float random(float low, float high) {
        seed_ ^= seed_ << 13;
        seed_ ^= seed_ >> 17;
        seed_ ^= seed_ << 5;
        return low + (high - low) * float(seed_ >> 8) / 16777215.f;
    }
    Status look(StackchanContext& ctx) {
        auto moved = ctx.motion.lookAt({random(.4f, 1.f), random(-.4f, .4f), random(-.02f, .2f)});
        if (moved.isErr())
            return moved;
        auto timing = ctx.audio.speaker.runtime.timing();
        if (timing.isErr())
            return Status::err(timing.error());
        nextLookUs_ = timing.value().now_us + 5000000;
        return Status::ok({});
    }
    Status volumeMenu(StackchanContext& ctx, int percent) {
        MessageBuffer<128> output;
        LocalizationValue number{"percent", double(percent)};
        auto title = ctx.i18n.localize("media.volume", output, &number, 1);
        if (title.isErr() || !copyLabel(choices_.item.button.label, title.value()))
            return Status::err(SC_INVALID);
        unsigned nearest = percent ? 0 : 3;
        for (unsigned i = 0; i < 4; ++i) {
            if (percent && i < 3 &&
                __builtin_abs(levels[i] - percent) < __builtin_abs(levels[nearest] - percent))
                nearest = i;
            auto label = ctx.i18n.localize(levelKeys[i], output);
            if (label.isErr() || !copyLabel(choices_.options[i].label, label.value()))
                return Status::err(SC_INVALID);
            copyLabel(choices_.options[i].value, levelValues[i]);
        }
        copyLabel(choices_.item.value, levelValues[nearest]);
        return ctx.ui.addDrawerItem(choices_);
    }

  public:
    Status install(StackchanContext& ctx) {
        int percent = volume::defaultPercent;
        PreferenceBuffer<32> previous;
        if (Preference::get("tts", "volume", previous).isOk()) {
            if (previous.header.kind == SC_PREF_TEXT)
                percent = volume::percent(previous.text().data, previous.text().size);
            if (previous.header.kind == SC_PREF_INT)
                percent = previous.header.number > 0 ? 100 : 0;
        }
        auto volume = volumeMenu(ctx, percent);
        if (volume.isErr())
            return volume;
        DrawerItem toggle{{lookAction, "media:look-around", {}, {}}, SC_DRAWER_TOGGLE, 0, 0, {}};
        MessageBuffer<64> buffer;
        auto label = ctx.i18n.localize("drawer.lookAround", buffer);
        if (label.isErr() || !copyLabel(toggle.button.label, label.value()))
            return Status::err(SC_INVALID);
        return ctx.ui.addDrawerItem(toggle);
    }
    Status select(StackchanContext& ctx, Text value) {
        for (unsigned i = 0; i < 4; ++i) {
            if (!same(value, levelValues[i]))
                continue;
            PreferenceBuffer<8> buffer;
            auto saved = Preference::setText("tts", "volume", value, buffer);
            return saved.isErr() ? saved : volumeMenu(ctx, levels[i]);
        }
        return Status::err(SC_INVALID);
    }
    Status stop(StackchanContext& ctx) {
        nextLookUs_ = 0;
        ctx.motion.lookAway();
        ctx.ui.setDrawerButtonState("media:look-around", false);
        return ctx.motion.setTorque(false);
    }
    Status toggle(StackchanContext& ctx) {
        if (nextLookUs_)
            return stop(ctx);
        auto status = ctx.motion.setTorque(true);
        if (status.isOk())
            status = look(ctx);
        if (status.isOk())
            status = ctx.ui.setDrawerButtonState("media:look-around", true);
        if (status.isOk())
            status = ctx.lifecycle.schedule(1);
        if (status.isErr())
            stop(ctx);
        return status;
    }
    uint32_t advance(StackchanContext& ctx) {
        if (!nextLookUs_)
            return 0;
        auto timing = ctx.audio.speaker.runtime.timing();
        if (timing.isErr()) {
            stop(ctx);
            return 0;
        }
        const auto now = timing.value().now_us;
        if (now >= nextLookUs_) {
            if (look(ctx).isErr()) {
                stop(ctx);
                return 0;
            }
            return 5000;
        }
        return unsigned((nextLookUs_ - now + 999) / 1000);
    }
};
} // namespace media_suite
