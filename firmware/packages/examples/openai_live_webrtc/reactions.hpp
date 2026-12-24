#pragma once
#include <stackchan/live_abi.h>
#include <stackchan/mod.hpp>

namespace stackchan::live {
constexpr sc_live_field paths[]{{"type"},
                                {"event_id"},
                                {"end_ms"},
                                {"source_event_type"},
                                {"source_event_id"},
                                {"trigger_id"},
                                {"delegation_id"},
                                {"event.type"},
                                {"event.decision.answers", "type", "choice", "name", "expression", "choice"},
                                {"event.decision.answers", "type", "choice", "name", "gesture", "choice"},
                                {"event.decision.answers", "type", "choice", "name", "hands", "choice"}};
struct Reaction {
    bool changeExpression{}, nod{};
    Emotion emotion{};
    Text hand{}, prop{};
};
class Reactions {
    struct Key {
        const char* data{};
        unsigned size{}, fingerprint{};
        template <size_t N> bool equals(const char (&name)[N]) const {
            return size == N - 1 && !__builtin_memcmp(data, name, N - 1);
        }
    };
    struct Fragment {
        char id[768];
        uint16_t bytes{};
        uint32_t fingerprint{};
        uint32_t sequence{};
        double end{};
    };
    struct Direction {
        Fragment entries[64]{};
        uint32_t next{}, lastSequence{};
        double lastEnd{};
    };
    Direction directions_[2]{};
    uint32_t sequence_{};
    int latest_ = -1;

    static Key text(const sc_live_event& e, unsigned i) {
        const auto& v = e.values[i];
        if (v.kind != SC_LIVE_STRING || v.offset > e.bytes || v.length > e.bytes - v.offset)
            return {};
        return {e.text + v.offset, v.length, v.fingerprint};
    }
    static int direction(Key type) {
        if (type.equals("session.input_transcript.delta"))
            return 0;
        if (type.equals("session.output_transcript.delta"))
            return 1;
        return -1;
    }
    // Bound interpreter work for long UTF-8 event IDs even when the guest
    // toolchain implements variable-length memcmp one byte at a time.
    static bool sameId(const char* stored, Key id) {
        unsigned pos = 0;
        while (id.size - pos >= sizeof(uint64_t)) {
            uint64_t a, b;
            __builtin_memcpy(&a, stored + pos, sizeof(a));
            __builtin_memcpy(&b, id.data + pos, sizeof(b));
            if (a != b)
                return false;
            pos += sizeof(a);
        }
        return !__builtin_memcmp(stored + pos, id.data + pos, id.size - pos);
    }
    static Fragment* find(Direction& d, Key id) {
        for (unsigned i = 0; i < 64 && i < d.next; ++i) {
            auto& e = d.entries[i];
            if (e.fingerprint == id.fingerprint && e.bytes == id.size && sameId(e.id, id))
                return &e;
        }
        return nullptr;
    }
    static bool expression(Key choice, Emotion& emotion) {
        if (choice.equals("neutral"))
            emotion = Emotion::neutral;
        else if (choice.equals("happy"))
            emotion = Emotion::happy;
        else if (choice.equals("sad"))
            emotion = Emotion::sad;
        else if (choice.equals("concerned"))
            emotion = Emotion::doubtful;
        else
            return false;
        return true;
    }

  public:
    void clear() {
        for (auto& d : directions_)
            d.next = d.lastSequence = 0;
        sequence_ = 0;
        latest_ = -1;
    }
    Reaction consume(const sc_live_event& e) {
        if (!e.present || e.bytes > sizeof(e.text))
            return {};
        const auto type = text(e, 0);
        int source = direction(type);
        const auto id = text(e, source >= 0 ? 1 : 4);
        if (!id.size || id.size > sizeof(Fragment::id) || e.values[source >= 0 ? 1 : 4].utf16_units > 256)
            return {};
        if (source >= 0) {
            auto& d = directions_[source];
            const auto& end = e.values[2];
            if (end.kind == SC_LIVE_NUMBER && __builtin_isfinite(end.number) && !find(d, id)) {
                auto& fragment = d.entries[d.next++ % 64];
                __builtin_memcpy(fragment.id, id.data, id.size);
                fragment.bytes = uint16_t(id.size);
                fragment.fingerprint = id.fingerprint;
                fragment.end = end.number;
                fragment.sequence = ++sequence_;
                latest_ = source;
            }
            return {};
        }
        source = direction(text(e, 3));
        if (!type.equals("decision.event") || source < 0 || source != latest_ || !text(e, 5).size ||
            e.values[6].kind != SC_LIVE_NULL || !text(e, 7).equals("decision.completed"))
            return {};
        auto& d = directions_[source];
        auto* fragment = find(d, id);
        if (!fragment ||
            (d.lastSequence && (fragment->end < d.lastEnd ||
                                (fragment->end == d.lastEnd && fragment->sequence <= d.lastSequence))))
            return {};
        Reaction result{};
        result.changeExpression = expression(text(e, 8), result.emotion);
        const auto gesture = text(e, 9);
        result.nod = gesture.equals("nod");
        const auto hands = text(e, 10);
        if (hands.equals("clap"))
            result.hand = "clap";
        else if (hands.equals("think"))
            result.hand = "thinking";
        else if (hands.equals("janken"))
            result.hand = "rock-paper-scissors";
        else if (hands.equals("book"))
            result.prop = "read-book";
        else if (hands.equals("guitar"))
            result.prop = "play-guitar";
        else if (hands.equals("mug"))
            result.prop = "drink-mug";
        else if (hands.equals("camera"))
            result.prop = "take-photo";
        if (!result.changeExpression && !result.nod && !result.hand.size && !result.prop.size &&
            !gesture.equals("none"))
            return {};
        d.lastEnd = fragment->end;
        d.lastSequence = fragment->sequence;
        return result;
    }
};
} // namespace stackchan::live
