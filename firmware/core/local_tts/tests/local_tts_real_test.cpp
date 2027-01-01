#include "../local_tts.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <vector>
#include <string>
#include <iterator>

static std::vector<char> load(const std::string &path) {
    std::ifstream stream(path, std::ios::binary);
    std::vector<char> bytes((std::istreambuf_iterator<char>(stream)), {});
    assert(!bytes.empty());
    return bytes;
}

struct Capture { uint32_t samples{}, hash{2166136261u}; bool nonzero{}; };
static bool capture(void *user, const int16_t *pcm, size_t n) {
    auto &c = *static_cast<Capture *>(user);
    for (size_t i = 0; i < n; ++i) {
        c.nonzero |= pcm[i] != 0;
        c.hash = (c.hash ^ static_cast<uint16_t>(pcm[i])) * 16777619u;
    }
    c.samples += n;
    return true;
}

int main(int argc, char **argv) {
    if (argc != 3) {
        std::fprintf(stderr, "usage: local-tts-real-test /path/kome/models /path/mame/models\n");
        return 2;
    }
    const std::string kp = argv[1], mp = argv[2];
    const auto yomi = load(kp + "/mame-yomi.bin");
    assert(yomi == load(mp + "/mame-yomi.bin"));
    struct Case { const char *name; const char *text; };
    const Case cases[] = {
        {"greeting", u8"こんにちは。今日もよろしくね。"},
        {"time", u8"午後3時15分です。"},
        {"number", u8"整理券の番号は42番です。"},
        {"mixed", u8"こんにちは。Hello!"},
    };
    const struct Profile { sc_local_tts_kind kind; const char *name; std::string model, english; int voice; } profiles[] = {
        {SC_LOCAL_KOME, "kome-min", kp + "/kome-min.bin", kp + "/words.bin", 0},
        {SC_LOCAL_KOME, "kome", kp + "/kome.bin", kp + "/words.bin", 0},
        {SC_LOCAL_MAME, "mame-mio", mp + "/chibi-tts-looped-cnn.bin", mp + "/english.bin", 1},
    };
    puts("engine,case,samples,first_us,total_us,memory_peak,pcm_hash");
    for (const auto &profile : profiles) {
        const auto voice = load(profile.model), english = load(profile.english);
        const sc_local_tts_config config{profile.kind, {voice.data(), voice.size()}, {yomi.data(), yomi.size()},
                                        {english.data(), english.size()}, false, false, true, 0};
        sc_local_tts *engine = nullptr;
        assert(sc_local_tts_create(&config, &engine) == SC_LOCAL_TTS_OK);
        for (const auto &sample : cases) {
            Capture output;
            sc_local_tts_stats stats;
            assert(sc_local_tts_speak(engine, sample.text, std::strlen(sample.text), {profile.voice, 1.0f, 0.5f, 42},
                                      capture, &output, &stats) == SC_LOCAL_TTS_OK);
            assert(output.samples > 0 && output.samples == stats.samples && output.nonzero);
            std::printf("%s,%s,%u,%lld,%lld,%zu,%08x\n", profile.name, sample.name, output.samples,
                        static_cast<long long>(stats.first_audio_us), static_cast<long long>(stats.total_us),
                        stats.memory_peak, output.hash);
        }
        sc_local_tts_destroy(engine);
    }
}
