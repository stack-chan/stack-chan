#include "../../../../../host/runtime/chat_audioio_fragments.hpp"
#include <array>
#include <cassert>
#include <cstdio>
#include <string>

class Receiver {
    std::array<uint8_t, 128 * 1024> ring_;
    std::array<uint8_t, SC_WS_MESSAGE_LIMIT> message_;
    stackchan::chat_audioio::AudioFragments codec_;
    stackchan::websocket::WorkerInbox inbox_;
    struct Packet {
        sc_ws_worker_event header;
        std::array<char, SC_WS_MESSAGE_LIMIT> data;
    } output_;

  public:
    explicit Receiver(uint32_t codec)
        : codec_(codec), inbox_(ring_.data(), ring_.size(), message_.data(), message_.size()) {
        inbox_.stream(stackchan::chat_audioio::AudioFragments::ingest, &codec_);
        inbox_.connected();
        take(SC_WS_CONNECTED);
    }
    void frame(unsigned opcode, bool fin, std::string_view bytes) {
        size_t pos = 0;
        do {
            size_t n = std::min<size_t>(bytes.size() - pos, 512);
            inbox_.fragment(opcode, fin, pos, bytes.size(), bytes.data() + pos, n);
            pos += n;
        } while (pos < bytes.size());
    }
    std::string_view take(unsigned kind) {
        assert(inbox_.next(&output_, sizeof(output_)));
        assert(output_.header.kind == kind);
        return {output_.data.data(), output_.header.length};
    }
    void expect(size_t n, bool print = false) {
        assert(take(SC_WS_PCM).size() == n);
        if (print)
            std::printf("%zu\n", n);
    }
};
int main(int argc, char**) {
    bool print = argc == 2;
    const std::string prefix =
        R"({"unrelated":{"delta":"nested"},"type":"response.output_audio.delta","delta":")";
    Receiver openAI(SC_WS_OPENAI_PCM);
    openAI.frame(1, false, prefix + std::string(15996, 'A'));
    openAI.take(SC_WS_IDLE);
    openAI.frame(0, false, "AAAA");
    openAI.expect(12000, print);
    openAI.frame(0, true, "AAAAAA==\"}");
    openAI.expect(4, print);
    openAI.frame(1, true, prefix + "AQACAAMA\"}");
    auto samples = openAI.take(SC_WS_PCM);
    assert(samples.size() == 6 && samples[0] == 1 && samples[2] == 2 && samples[4] == 3);
    if (print)
        std::printf("%zu\n", samples.size());
    openAI.frame(1, true, prefix + "AQAC");
    openAI.take(SC_WS_FAILED);
    Receiver deepgram(SC_WS_DEEPGRAM_PCM);
    deepgram.frame(2, true, std::string(7998, 'a'));
    deepgram.take(SC_WS_IDLE);
    deepgram.frame(2, true, "xx");
    auto ready = deepgram.take(SC_WS_PCM);
    assert(ready.size() == 8000 && ready.substr(7998) == "xx");
    if (print)
        std::printf("%zu\n", ready.size());
    deepgram.frame(2, true, "xyz!");
    deepgram.frame(1, true, R"({"type":"ConversationText"})");
    deepgram.take(SC_WS_TEXT);
    deepgram.frame(1, true, R"({"type":"AgentAudioDone"})");
    auto tail = deepgram.take(SC_WS_PCM);
    assert(tail == "xyz!");
    if (print)
        std::printf("%zu\n", tail.size());
    deepgram.take(SC_WS_TEXT);
    struct Variant {
        uint32_t codec;
        const char* prefix;
        const char* end;
        unsigned threshold, skip;
    };
    for (
        Variant v :
        {Variant{
             SC_WS_GEMINI_PCM,
             R"({"serverContent":{"modelTurn":{"parts":[{"inlineData":{"mimeType":"audio/pcm;rate=24000","data":")",
             R"("}}]},"turnComplete":true}})", 12000, 0},
         Variant{SC_WS_HUME_PCM, R"({"type":"audio_output","data":")", R"("})", 24000, 44},
         Variant{SC_WS_ELEVEN_PCM, R"({"type":"audio","audio_event":{"audio_base_64":")", R"("}})", 8000,
                 0}}) {
        Receiver recv(v.codec);
        unsigned quanta = (v.threshold + v.skip + 2) / 3;
        recv.frame(1, false, std::string(v.prefix) + std::string((quanta - 1) * 4, 'A'));
        recv.take(SC_WS_IDLE);
        recv.frame(0, false, "AAAA");
        auto first = recv.take(SC_WS_PCM);
        assert(first.size() == ((quanta * 3 - v.skip) & ~1u));
        unsigned more = 32000;
        if ((3 * quanta - v.skip) % 2)
            more += 4;
        recv.frame(0, true, std::string(more, 'A') + v.end);
        size_t remaining = (3 * quanta - v.skip) - first.size() + 3 * more / 4;
        while (remaining) {
            auto piece = recv.take(SC_WS_PCM);
            assert(!piece.empty() && piece.size() <= remaining);
            remaining -= piece.size();
        }
        auto metadata = recv.take(SC_WS_AUDIO_METADATA);
        assert(metadata.size() < 256 && stackchan::JsonView::parse(metadata.data(), metadata.size()).valid());
        recv.take(SC_WS_IDLE);
    }
}
