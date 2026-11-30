#include "../../../../host/runtime/chat_audioio_stream.hpp"
#include <cassert>
#include <cstdio>
#include <string>

int main(int argc, char**) {
    using namespace stackchan::chat_audioio;
    OpenAiPcmStream openAi;
    const std::string prefix =
        R"({"unrelated":{"delta":"nested"},"type":"response.output_audio.delta","delta":")";
    auto message = prefix + std::string(15996, 'A');
    assert(openAi.consume(message, false, true).bytes.empty());
    message += "AAAA";
    auto full = openAi.consume(message, false, false);
    assert(full.kind == SC_WS_PCM && full.bytes.size() == 12000);
    if (argc == 2)
        std::printf("%zu\n", full.bytes.size());
    message += "AAAAAA==\"}";
    auto rest = openAi.consume(message, true, false);
    assert(rest.kind == SC_WS_PCM && rest.bytes.size() == 4);
    if (argc == 2)
        std::printf("%zu\n", rest.bytes.size());
    auto small = openAi.consume(prefix + "AQACAAMA\"}", true, true);
    assert(small.bytes.size() == 6 && small.bytes[0] == 1 && small.bytes[2] == 2 && small.bytes[4] == 3);
    if (argc == 2)
        std::printf("%zu\n", small.bytes.size());
    auto incomplete = openAi.consume(prefix + "AQAC", true, true);
    assert(incomplete.kind == SC_WS_FAILED);
    DeepgramPcmStream deepgram;
    const std::string shortBlock(7998, 'a');
    assert(DeepgramPcmStream::binary(&deepgram, shortBlock, true, true).bytes.empty());
    auto ready = DeepgramPcmStream::binary(&deepgram, "xx", true, true);
    assert(ready.bytes.size() == 8000 && ready.bytes.substr(7998) == "xx");
    if (argc == 2)
        std::printf("%zu\n", ready.bytes.size());
    assert(DeepgramPcmStream::binary(&deepgram, "xyz!", true, true).bytes.empty());
    assert(DeepgramPcmStream::text(&deepgram, R"({"type":"ConversationText"})", true, true).bytes.empty());
    auto tail = DeepgramPcmStream::text(&deepgram, R"({"type":"AgentAudioDone"})", true, true);
    assert(tail.bytes == "xyz!");
    if (argc == 2)
        std::printf("%zu\n", tail.bytes.size());
}
