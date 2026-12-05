#include "channel_fixture.hpp"
// This native fixture links host and guest code in one process. Keep the SDK
// types separate from the same-named host types normally isolated by WASM.
#define stackchan media_test_sdk
#include "stackchan/media.hpp"
#undef stackchan
#include "stackchan_mp3.hpp"
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <vector>

using namespace media_test_sdk;
namespace {
ModMp3 decoder;
std::vector<uint8_t> mp3;
std::vector<int16_t> played;
size_t cursor, maxFragment;
unsigned gets, releases, rate;
bool http, leased, failRead;
bool channels;
ChannelFixture audio;
std::optional<sc_audio_end> currentEvent;
unsigned speechEndedEvents;
SpeechEnded lastSpeech;
Status onSpeechEnded(StackchanContext&, SpeechEnded value) {
    lastSpeech = value;
    ++speechEndedEvents;
    return Status::ok({});
}
void awaitAudio(bool eventExpected = true) {
    currentEvent = audio.wait();
    assert(currentEvent.has_value() == eventExpected);
    if (eventExpected) {
        Mod mod{};
        mod.onSpeechEnded = onSpeechEnded;
        assert(dispatch(mod, SC_AUDIO_ENDED) == SC_OK);
        currentEvent.reset();
    }
}

float volume;
void play(media::MediaPlayer& player) {
    for (unsigned n = 0; n < 100000 && player.state() != media::State::ended; ++n)
        assert(player.pump().isOk());
    assert(player.state() == media::State::ended);
}
}
extern "C" int32_t stackchan_call(uint32_t op, void* data, uint32_t size) {
    if (op == SC_AUDIO_END_READ) {
        assert(size == sizeof(sc_audio_end));
        if (!currentEvent)
            return SC_UNAVAILABLE;
        std::memcpy(data, &*currentEvent, sizeof(sc_audio_end));
        return SC_OK;
    }
    if (op >= SC_AUDIO_LEASE_OPEN && op <= SC_AUDIO_MEDIA_GAIN)
        return channels ? audio.call(op, data, size, leased) : SC_UNAVAILABLE;
    switch (op) {
    case SC_MP3_OPEN: return decoder.open();
    case SC_MP3_CLOSE: decoder.close(); return SC_OK;
    case SC_MP3_FEED: return decoder.feed(static_cast<const uint8_t*>(data), size);
    case SC_MP3_PUMP: {
        assert(leased || audio.mediaPlaying());
        auto& frame = *static_cast<sc_media_frame*>(data);
        const int16_t* samples{};
        auto code = decoder.next(frame, samples);
        if (code == SC_OK && samples && !frame.discard) {
            rate = frame.sample_rate;
            played.insert(played.end(), samples, samples + frame.frames);
        }
        return code;
    }
    case SC_HTTP_OPEN:
        assert(!http);
        http = true; cursor = 0; ++gets;
        static_cast<sc_http_open*>(data)->status = 200;
        return SC_OK;
    case SC_HTTP_READ: {
        assert(http);
        if (failRead) return SC_IO;
        size_t count = std::min({mp3.size() - cursor, maxFragment, size - sizeof(sc_http_read)});
        static_cast<sc_http_read*>(data)->count = count;
        std::memcpy(static_cast<uint8_t*>(data) + sizeof(sc_http_read), mp3.data() + cursor, count);
        cursor += count;
        return SC_OK;
    }
    case SC_HTTP_CLOSE: http = false; return SC_OK;
    case SC_AUDIO_ACQUIRE: assert(!leased); leased = true; return SC_OK;
    case SC_AUDIO_RELEASE: assert(leased); leased = false; ++releases; return SC_OK;
    case SC_AUDIO_VOLUME: std::memcpy(&volume, data, sizeof(float)); return SC_OK;
    default: return SC_UNAVAILABLE;
    }
}
int main(int argc, char** argv) {
    assert(argc == 3);
    std::ifstream file(argv[1], std::ios::binary);
    mp3.assign(std::istreambuf_iterator<char>(file), {});
    // ID3 payload contains fake sync and spans multiple HTTP fragments.
    std::vector<uint8_t> tag(3010, 0xff);
    uint8_t header[]{'I','D','3',4,0,0,0,0,23,56};
    std::copy(header, header + sizeof(header), tag.begin());
    mp3.insert(mp3.begin(), tag.begin(), tag.end());
    media::MediaPlayer player;
    const media::Source finite{"http://fixture/track.mp3", media::Mode::finite};
    maxFragment = SC_MEDIA_CHUNK;
    assert(player.open(finite, 0.4f).isOk());
    play(player);
    assert(!leased && !http && gets == 1 && volume == 0.4f && rate == 44100 && played.size() > 44100);
    assert(std::abs(player.progress().position - double(played.size()) / rate) < .00001);
    const auto expected = played;
    std::ofstream(argv[2], std::ios::binary).write(reinterpret_cast<const char*>(played.data()), played.size()*2);
    assert(player.stop().isOk());
    maxFragment = 7;
    played.clear();
    assert(player.open(finite).isOk());
    while (played.empty()) assert(player.pump().isOk());
    assert(player.pause().isOk() && !leased && player.pump().value() == 0);
    assert(player.setVolume(.75f).isOk());
    assert(!http && player.resume().isOk());
    assert(player.pump().isOk() && leased && volume == .75f);
    play(player);
    assert(played == expected);
    played.clear();
    assert(player.seek(0).isOk() && player.pump().isOk() && player.pause().isOk());
    assert(player.seek(.5).isOk() && player.state() == media::State::paused && !http && !leased);
    assert(player.resume().isOk());
    play(player);
    size_t discarded = expected.size() - played.size();
    assert(discarded >= 44100 / 2 && discarded < 44100 / 2 + 1152);
    assert(std::equal(played.begin(), played.end(), expected.begin() + discarded));
    assert(player.stop().isOk());
    const auto tail = mp3.back();
    mp3.pop_back();
    assert(player.open(finite).isOk());
    while (player.pump().isOk() && player.state() != media::State::ended) {}
    assert(player.state() == media::State::error && !http && !leased);
    assert(player.stop().isOk());
    assert(player.open({"http://fixture/live", media::Mode::live}).isOk());
    failRead = true;
    assert(player.pump().isOk() && player.pump().value() == 1000);
    assert(player.state() == media::State::retrying && !http && !leased);
    failRead = false;
    assert(player.pump().isOk() && http && leased);
    assert(player.stop().isOk() && !http && !leased);

    channels = true;
    auto speechResult = AudioLease::open(AudioChannel::speech);
    assert(speechResult.isOk());
    auto speech = speechResult.value();
    assert(AudioLease::open(AudioChannel::speech).error() == SC_BUSY);
    assert(!speech.playSfx({440, 25}).isOk());
    assert(speech.startSay({nullptr, 1}).error() == SC_INVALID);
    assert(speech.startSay({"a\0b", 3}).error() == SC_INVALID);
    assert(player.open(finite, .25f).isOk());
    const auto interruptedGets = gets;
    // Repeat clean finite input after testing the failure fixture above.
    mp3.push_back(tail);
    played.clear();
    while (played.empty())
        assert(player.pump().isOk());
    assert(gets == interruptedGets + 1 && audio.mediaPlaying());
    const auto beforeInterrupted = played.size();
    const auto beforeInterruptedCursor = cursor;
    const auto beforeInterruptedSeconds = player.progress().position;
    const auto started = speech.startSay("end");
    assert(started.isOk() && started.value() && !audio.mediaPlaying());
    assert(player.pump().value() == 20 && player.interrupted() && http);
    assert(played.size() == beforeInterrupted && cursor == beforeInterruptedCursor);
    assert(player.progress().position == beforeInterruptedSeconds);
    assert(player.setVolume(.6f).isOk());
    auto toneResult = AudioLease::open(AudioChannel::sfx);
    assert(toneResult.isOk());
    auto tone = toneResult.value();
    assert(tone.playSfx({440, 40}).error() == SC_BUSY);
    awaitAudio();
    assert(speechEndedEvents == 1 && lastSpeech.id == started.value() &&
           lastSpeech.reason == SpeechEndReason::completed && lastSpeech.status == SC_OK);
    assert(audio.mediaPlaying() && audio.gain() == .6f);
    assert(player.pump().isOk() && !player.interrupted());
    const auto pending = speech.startSay("abort");
    assert(pending.isOk() && player.pump().value() == 20);
    assert(speech.abort().isOk());
    awaitAudio();
    assert(speechEndedEvents == 2 && lastSpeech.id == pending.value() &&
           lastSpeech.reason == SpeechEndReason::cancelled && lastSpeech.status == SC_OK);
    const auto rejected = speech.startSay("error");
    assert(rejected.isOk() && player.pump().value() == 20);
    awaitAudio();
    assert(speechEndedEvents == 3 && lastSpeech.id == rejected.value() &&
           lastSpeech.reason == SpeechEndReason::failed && lastSpeech.status == SC_IO);
    assert(audio.mediaPlaying() && http);
    assert(tone.playSfx({0, 40}).error() == SC_INVALID);
    assert(tone.playSfx({440, 251}).error() == SC_INVALID);
    const auto blip = tone.playSfx({440, 25});
    assert(blip.isOk() && player.pump().value() == 20);
    awaitAudio(false);
    assert(audio.mediaPlaying() && audio.nonzeroSamples() > 0);
    play(player);
    assert(!http && !audio.mediaPlaying() && played == expected && gets == interruptedGets + 1);
    assert(player.stop().isOk());

    assert(player.open(finite).isOk() && player.pump().isOk() && http && audio.mediaPlaying());
    assert(speech.startSay("abort").isOk());
    assert(player.pause().isOk() && !http);
    assert(speech.close().isOk());
    awaitAudio(false);
    assert(!audio.mediaPlaying() && player.state() == media::State::paused);
    assert(player.stop().isOk());
    assert(tone.close().isOk());
    auto fresh = AudioLease::open(AudioChannel::speech);
    assert(fresh.isOk() && fresh.value().startSay("abort").isOk());
    audio.reset();
    assert(!audio.mediaPlaying() && audio.wait() == std::nullopt);
    assert(fresh.value().startSay("end").error() == SC_UNAVAILABLE);
    std::puts("media output and HTTP cursor preserved across speech completion, abort, failure, and SFX");
}
