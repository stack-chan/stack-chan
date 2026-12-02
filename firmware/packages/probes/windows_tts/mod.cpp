#include "stackchan/windows_tts.hpp"
#include "../https_pcm/player.hpp"

#ifndef STACKCHAN_PCM_ORIGIN
#error                                                                                                       \
    "Build with packages/probes/https_pcm/build.py --source ../windows_tts/mod.cpp --origin https://HOST:PORT"
#endif

namespace {
using namespace stackchan;
static_assert(__builtin_strncmp(STACKCHAN_PCM_ORIGIN,"https://",8) == 0);
constexpr Text passage =
    "こんにちは、スタックチャンです。今朝、窓を開けたら、向かいの庭のキンモクセイが、昨日よりも少し強く香っていました。"
    "散歩に出ると、いつもの公園では、落ち葉を集めている人のそばを、小さな犬が何度も行ったり来たりしていました。"
    "ベンチに腰を下ろして耳を澄ますと、遠くを走る電車の音と、木の上で鳴く鳥の声が聞こえてきます。"
    "帰り道にはパン屋に寄って、焼きたての丸いパンを一つ買いました。"
    "こんなふうに急がずに歩くと、いつもの町にも、まだ知らない景色がたくさんありますね。";
struct Narration {
    static constexpr uint32_t maxBytes = 120 * streaming::sampleRate * 2;
    voice::WindowsTts provider{STACKCHAN_PCM_ORIGIN "/synthesize"};
    voice::Synthesis* session{};
    Status open() {
        auto opened = provider.open({{}, {streaming::sampleRate,1}});
        if (opened.isErr()) return Status::err(SC_IO);
        session = opened.value();
        auto sent = session->write(passage).andThen([&](Unit) { return session->endInput(); });
        if (sent.isOk()) return Status::ok({});
        close();
        return Status::err(SC_IO);
    }
    Result<Bytes> read(Http::Chunk<8192>& chunk) {
        auto samples = session->output().read(reinterpret_cast<int16_t*>(chunk.data),sizeof(chunk.data)/2);
        return samples.isOk() ? Result<Bytes>::ok({chunk.data,2*samples.value()}) : Result<Bytes>::err(SC_IO);
    }
    bool complete(uint32_t bytes) const { return bytes > 0; }
    Status close() {
        if (session) session->close();
        session = nullptr;
        return Status::ok({});
    }
};
Narration source;
streaming::Player<Narration> player(source,STACKCHAN_PCM_ORIGIN "/report");
}
STACKCHAN_MOD(stackchan::streaming::mod<player>)
