#include "stackchan/whisper_stt.hpp"
#include <cassert>
#include <cstring>
#include <string>
using namespace stackchan;
using namespace stackchan::voice;
static int opened, closed, reads, callbacks, status = 200;
static std::string transcript;
static int16_t audio[96000];
extern "C" int32_t stackchan_call(uint32_t op, void* data, uint32_t size) {
    if (op == SC_HTTP_OPEN) {
        ++opened;
        reads = 0;
        auto* hdr = static_cast<sc_http_open*>(data);
        const char* bytes = reinterpret_cast<char*>(hdr + 1);
        assert(std::string(bytes, hdr->url_size) == "https://api.openai.com/v1/audio/transcriptions");
        assert(std::string(bytes + hdr->url_size + hdr->content_type_size, hdr->authorization_size) ==
               "Bearer test-token");
        std::string body(bytes + hdr->url_size + hdr->content_type_size + hdr->authorization_size,
                         hdr->body_size);
        assert(body.find("name=\"language\"\r\n\r\nja") != body.npos);
        assert(body.find("name=\"model\"\r\n\r\nwhisper-1") != body.npos);
        const auto wav = body.find("RIFF");
        assert(wav != body.npos && body.substr(wav + 8, 8) == "WAVEfmt " &&
               body.substr(wav + 36, 4) == "data");
        uint32_t len;
        memcpy(&len, body.data() + wav + 40, 4);
        assert(len == 192000 && !memcmp(body.data() + wav + 44, audio, len));
        assert(body.substr(wav + 44 + len).find("--\r\n") != body.npos);
        assert(size == sizeof(*hdr) + hdr->url_size + hdr->content_type_size + hdr->authorization_size +
                           hdr->body_size);
        hdr->status = status;
    } else if (op == SC_HTTP_READ) {
        const std::string response = reads++ ? "" : "{\"text\":\"こんにちは\"}";
        auto* hdr = static_cast<sc_http_read*>(data);
        hdr->count = response.size();
        memcpy(hdr + 1, response.data(), response.size());
    } else if (op == SC_HTTP_CLOSE)
        ++closed;
    else
        assert(false);
    return 0;
}
int main() {
    static WhisperSTT<> stt("test-token");
    bool cancelled = false;
    const STT::Options options{"turn",
                               {16000, 1},
                               {nullptr,
                                [](void*, const Transcript& t) {
                                    assert(t.final);
                                    transcript.assign(t.text.data, t.text.size);
                                    ++callbacks;
                                }},
                               {&cancelled}};
    for (int round = 0; round < 4; round++) {
        auto session = stt.open(options);
        assert(session.isOk() && stt.open(options).isErr());
        auto* recording = session.value();
        if (round) {
            for (size_t i = 0; i < 96000; ++i)
                audio[i] = int16_t(i);
            assert(recording->input().write({audio, 96000}).isOk());
            assert(recording->input().write({audio, 1}).isErr());
        }
        if (round == 2)
            status = 401;
        if (round == 3)
            cancelled = true;
        auto result = recording->finish();
        assert(result.isOk() == (round <= 1));
        assert(recording->finish().isOk() == result.isOk());
        if (round == 0)
            assert(transcript.empty() && !opened);
        if (round == 1)
            assert(transcript == "こんにちは");
        recording->close();
    }
    assert(opened == 2 && closed == 2 && callbacks == 2);
    cancelled = false;
    auto stereo = options;
    stereo.format.channels = 2;
    auto partial = stt.open(stereo);
    assert(partial.isOk() && partial.value()->input().write({audio, 1}).isOk());
    assert(partial.value()->finish().isErr() && opened == 2);
    partial.value()->close();
}
