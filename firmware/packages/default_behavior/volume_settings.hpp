#pragma once
#include "stackchan/mod.hpp"
#include "stackchan/preferences.hpp"
#include "stackchan/volume.hpp"

namespace default_behavior {
using namespace stackchan;
class VolumeSettings {
    static constexpr unsigned defaultPercent = 10;
    WidgetHandle slider_{}, value_{};
    unsigned saved_{defaultPercent};
    bool playing_{}, pending_{};
    voice::MonoPcm<320> tone_{16000, {}};

    Status caption(StackchanContext& ctx, MainScreenHandle view, unsigned percent) {
        MessageBuffer<96> message;
        LocalizationValue arg{"percent", double(percent)};
        auto text = ctx.i18n.localize("settings.volumeValue", message, &arg, 1);
        return text.isErr() ? Status::err(text.error()) : view.setLabel(value_, text.value());
    }
    void start(StackchanContext& ctx, MainScreenHandle view) {
        if (playing_) {
            pending_ = true;
            return;
        }
        auto& io = ctx.audio.speaker.runtime;
        if (io.acquire({180, 5760}).isErr())
            return;
        playing_ = true;
        if (io.setVolume(1).isErr()) {
            close(ctx);
            return;
        }
        constexpr int16_t wave[]{0, 3135,  5793,  7568,  8192,  7568,  5793,  3135,
                                 0, -3135, -5793, -7568, -8192, -7568, -5793, -3135};
        for (unsigned i = 0; i < 320; ++i)
            tone_.samples[i] = wave[i % 16];
        for (unsigned i = 0; i < 6; ++i) {
            if (ctx.audio.speaker.write(tone_).isErr()) {
                close(ctx);
                return;
            }
        }
        if (view.schedule(120).isErr())
            close(ctx);
    }

  public:
    Status build(StackchanContext& ctx, MainScreenHandle view, unsigned step) {
        if (step == 0) {
            PreferenceBuffer<64> pref;
            saved_ = defaultPercent;
            if (Preference::get("tts", "volume", pref).isOk()) {
                if (pref.header.kind == SC_PREF_TEXT)
                    saved_ = volume::percent(pref.text().data, pref.text().size);
                if (pref.header.kind == SC_PREF_INT)
                    saved_ = pref.header.number > 0 ? 100 : 0;
            }
        } else if (step == 1) {
            auto label = view.leftLabel({}, {16, 58, 288, 28}, {});
            if (label.isErr())
                return Status::err(label.error());
            value_ = label.value();
        } else if (step == 2) {
            return caption(ctx, view, saved_);
        } else if (step == 3) {
            MessageBuffer<128> message;
            auto hint = ctx.i18n.localize("settings.volumeHint", message);
            if (hint.isErr())
                return Status::err(hint.error());
            auto label = view.leftLabel({}, {16, 166, 288, 40}, hint.value(), 0xbe19);
            return label.isOk() ? Status::ok({}) : Status::err(label.error());
        } else {
            auto track = view.slider({}, {12, 98, 296, 52}, saved_);
            if (track.isErr())
                return Status::err(track.error());
            slider_ = track.value();
        }
        return Status::ok({});
    }
    void slide(StackchanContext& ctx, MainScreenHandle view, WidgetHandle node, unsigned percent,
               bool released) {
        if (node.id != slider_.id || node.session != slider_.session)
            return;
        caption(ctx, view, percent);
        if (!released || percent == saved_)
            return;
        char storage[5]{};
        auto length = volume::format(percent, storage);
        PreferenceBuffer<8> buf;
        if (Preference::setText("tts", "volume", {storage, length}, buf).isErr()) {
            view.setSlider(slider_, saved_);
            caption(ctx, view, saved_);
            return;
        }
        saved_ = percent;
        view.setSlider(slider_, saved_);
        pending_ = true;
        if (!playing_ && view.schedule(1).isErr())
            pending_ = false;
    }
    void timeout(StackchanContext& ctx, MainScreenHandle view) {
        if (playing_)
            ctx.audio.speaker.runtime.release();
        playing_ = false;
        if (pending_) {
            pending_ = false;
            start(ctx, view);
        }
    }
    void close(StackchanContext& ctx) {
        if (playing_)
            ctx.audio.speaker.runtime.abortPlayback();
        playing_ = pending_ = false;
    }
};
} // namespace default_behavior
