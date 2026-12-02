#pragma once
#include "stackchan/balloon.hpp"

namespace chat_audioio {
using namespace stackchan;

class Presentation {
    static constexpr unsigned columns = (320 - 2 * 18) / 8;
    struct Line {
        char bytes[columns * 4]{};
        unsigned used{}, units{};
        Text text() const { return {bytes, used}; }
    };
    Line lines_[2]{};
    unsigned mouth_{}, shownMouth_{};
    bool secondLine_{};
    uint32_t balloonTick_{}, mouthTick_{};
    bool active_{}, dirty_{};

    void newLine() {
        if (secondLine_)
            lines_[0] = lines_[1];
        secondLine_ = true;
        lines_[1] = {};
    }
    Status flush(StackchanContext& ctx) {
        if (!dirty_)
            return Status::ok({});
        ShowBalloonOptions bounds;
        bounds.left = bounds.right = 0;
        bounds.bottom = 4;
        bounds.height = 44;
        const Text rows[] = {lines_[0].text(), lines_[1].text()};
        const auto status = ctx.ui.showBalloonLines(rows, secondLine_ ? 2 : 1, bounds);
        if (status.isOk())
            dirty_ = false;
        return status;
    }
    Status flushMouth(StackchanContext& ctx) {
        if (mouth_ == shownMouth_)
            return Status::ok({});
        const auto status = ctx.face.setMouthOpen(mouth_ / 10.0f);
        if (status.isOk())
            shownMouth_ = mouth_;
        return status;
    }

  public:
    Status start(StackchanContext& ctx, uint32_t now) {
        if (active_)
            return Status::ok({});
        active_ = true;
        balloonTick_ = mouthTick_ = now;
        return transcript(ctx, {}, true);
    }
    Status transcript(StackchanContext& ctx, Text chunk, bool more) {
        if (!active_)
            return Status::ok({});
        if (chunk.size && !chunk.data)
            return Status::err(SC_INVALID);
        if (!chunk.size && more) {
            secondLine_ = false;
            lines_[0] = {};
            dirty_ = true;
            return flush(ctx);
        }
        for (uint32_t i = 0; i < chunk.size;) {
            const auto c = static_cast<uint8_t>(chunk.data[i]);
            const unsigned n = c < 0x80 ? 1 : c < 0xe0 ? 2 : c < 0xf0 ? 3 : 4;
            if (n > chunk.size - i)
                return Status::err(SC_INVALID);
            if (c == '\n') {
                newLine();
            } else {
                if (lines_[secondLine_].units >= columns)
                    newLine();
                auto& line = lines_[secondLine_];
                detail::copy(line.bytes + line.used, chunk.data + i, n);
                line.used += n;
                line.units += n == 4 ? 2 : 1;
            }
            dirty_ = true;
            i += n;
        }
        return more ? Status::ok({}) : flush(ctx);
    }
    Status closeMouth(StackchanContext& ctx) {
        mouth_ = 0;
        return flushMouth(ctx);
    }
    void outputLevel(unsigned level) {
        if (active_)
            mouth_ = level >= 1900 ? 10 : (level + 100) / 200;
    }
    Status tick(StackchanContext& ctx, uint32_t now) {
        if (!active_)
            return Status::ok({});
        if (uint32_t(now - mouthTick_) >= 125) {
            mouthTick_ += (now - mouthTick_) / 125 * 125;
            const auto status = flushMouth(ctx);
            if (status.isErr())
                return status;
        }
        if (uint32_t(now - balloonTick_) < 300)
            return Status::ok({});
        balloonTick_ += (now - balloonTick_) / 300 * 300;
        return flush(ctx);
    }
    Status stop(StackchanContext& ctx) {
        if (!active_)
            return Status::ok({});
        active_ = dirty_ = false;
        const auto mouth = closeMouth(ctx);
        const auto balloon = ctx.ui.hideBalloon();
        return mouth.isErr() ? mouth : balloon;
    }
};
} // namespace chat_audioio
