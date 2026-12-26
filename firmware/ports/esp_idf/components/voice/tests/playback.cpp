#include "../playback_buffer.hpp"
#include "../playback_meter.hpp"
#include "../playback_pcm.hpp"

#include <cassert>
#include <vector>

using namespace stackchan::voice;

namespace {
std::vector<int16_t> render(uint32_t rate, const std::vector<int16_t>& source, size_t chunk) {
    PlaybackPcm pcm(rate);
    std::vector<int16_t> output;
    auto submit = [&](int16_t* samples, size_t frames) {
        assert(frames > 0 && frames <= PlaybackPcm::blockFrames);
        output.insert(output.end(), samples, samples + frames);
        return success();
    };
    for (size_t i = 0; i < source.size(); i += chunk)
        assert(pcm.render(source.data() + i, std::min(source.size() - i, chunk), false, submit) == success());
    assert(pcm.render(nullptr, 0, true, submit) == success());
    return output;
}

void testPcm() {
    std::vector<int16_t> source{INT16_MIN, INT16_MAX, 0, 1, -2, 3};
    for (int i = 0; i < 1500; ++i)
        source.push_back(int16_t(i * 37 - 26000));
    for (uint32_t rate : {8000, 11025, 12347, 16000, 22050, 24000, 32000, 44100, 47999, 48000}) {
        auto samples = render(rate, source, 13);
        assert(samples == render(rate, source, 1));
        assert(samples == render(rate, source, source.size()));
        assert(samples.size() == (source.size() * PlaybackPcm::rate + rate - 1) / rate);
        for (size_t i = 0; i < samples.size(); ++i) {
            const size_t index = i * rate / PlaybackPcm::rate;
            const int part = (i * rate) % PlaybackPcm::rate;
            const int right = source[std::min(index + 1, source.size() - 1)];
            const int expected =
                (source[index] * (PlaybackPcm::rate - part) + right * part) / PlaybackPcm::rate;
            assert(samples[i] == expected);
        }
        assert(samples.back() == source.back());
        auto one = render(rate, {73}, 1);
        assert(one.size() == (PlaybackPcm::rate + rate - 1) / rate);
        for (auto sample : one)
            assert(sample == 73);
    }
    PlaybackPcm pcm(8000);
    int calls = 0;
    auto fail = [&](int16_t*, size_t) -> Status {
        ++calls;
        return Failure::deadline_exceeded;
    };
    assert(pcm.render(source.data(), source.size(), false, fail) == Status(Failure::deadline_exceeded));
    assert(calls == 1);

    int16_t full[4]{INT16_MIN, INT16_MAX}, quarter[4]{INT16_MIN, INT16_MAX};
    PlaybackPcm::mix(full, 2, coreS3SpeakerVolume(255, 100));
    PlaybackPcm::mix(quarter, 2, coreS3SpeakerVolume(255, 25));
    assert(full[0] == full[1] && full[2] == full[3] && full[2] > 16000 && full[2] < 16400);
    assert(quarter[0] == quarter[1] && quarter[2] == quarter[3]);
    assert(std::abs(quarter[0] * 4 - full[0]) <= 140);
    PlaybackPcm::mix(full, 2, 0);
    for (auto sample : full)
        assert(sample == 0);
}
} // namespace

int main() {
    testPcm();
    PlaybackBuffer ring;
    assert(ring.open(32));
    int16_t input[75];
    for (int i=0;i<75;++i) input[i]=static_cast<int16_t>(i+1);
    assert(ring.append(input,3)==3 && ring.ready()==0 && !ring.prefilled());
    assert(ring.append(input+3,13)==13 && ring.ready()==4 && ring.prefilled());
    assert(ring.append(input+16,59)==16);
    const auto first = ring.next();
    ring.submitted();
    const auto second = ring.next();
    ring.submitted();
    assert(first.samples[0]==1 && second.samples[0]==5 && ring.borrowed()==2);
    assert(ring.append(input+32,4)==0);
    ring.retire(1);
    assert(ring.append(input+32,4)==4 && second.samples[0]==5);
    std::vector<int16_t> rendered(input,input+8);
    ring.retire(0);
    size_t accepted=36;
    while (accepted < 75 || ring.ready()) {
        if (accepted<75) accepted += ring.append(input+accepted,75-accepted);
        if (accepted==75) ring.seal();
        while (ring.ready() && ring.borrowed()<2) {
            auto block=ring.next();
            rendered.insert(rendered.end(),block.samples,block.samples+block.count);
            ring.submitted();
        }
        ring.retire(0);
    }
    assert(ring.drained() && rendered==std::vector<int16_t>(input,input+75));
    ring.close();

    PlaybackMeter meter;
    meter.begin();
    meter.arm(480);
    int16_t silence[4]{};
    int16_t signal[]{0,0,0,1};
    meter.reply.input(1234);
    meter.feed(silence,4,1,16000,2000);
    meter.reply.presented(2100,true);
    meter.feed(signal,4,1,16000,2200);
    meter.reply.presented(2300,true);
    meter.reply.presented(2399,false);
    meter.reply.presented(2450,true);
    meter.feed(signal,4,1,16000,2600);
    meter.end();
    auto timing = meter.reply.get(3000);
    assert(timing.nowUs==3000 && timing.lastInputUs==1234 && timing.firstOutputUs==2200);
    assert(timing.replyFrames==2 && timing.replyFirstFrameUs==2300 && timing.replyLastFrameUs==2450);
    assert(timing.replyMaxFrameGapUs==150);
    meter.begin();
    assert(!meter.reply.get(4000).firstOutputUs && !meter.reply.get(4000).replyFrames);
    meter.arm(480);
    meter.submitted(24);
    int16_t stereo[]{32767,-32768,0,1};
    meter.feed(stereo,4,2,48000,10);
    auto stats=meter.get(20);
    assert(stats.active && stats.outputFrames==2 && stats.submittedFrames==24 && stats.outputLevelQ15==16384);
    meter.silence(12);
    meter.silence(13);
    assert(meter.get(20).underruns==0 && !meter.get(20).active);
    meter.feed(stereo,4,2,48000,18);
    assert(meter.get(20).underruns==1 && meter.get(20).longestGapUs==6);
    meter.silence(20);
    meter.end();
    stats=meter.get(20);
    assert(!stats.active && stats.outputLevelQ15==0 && stats.peakLevelQ15==16384 && stats.outputFrames==4);
    assert(stats.underruns==1 && stats.outputSampleRate==48000);
    meter.begin();
    meter.arm(480);
    int16_t block[480]{};
    block[0] = 32767;
    meter.feed(block, 480, 1, 48000, 100000);
    assert(meter.get(115000).active && !meter.get(121000).active && meter.get(121000).outputLevelQ15 == 0);
    assert(meter.get(121000).underruns == 0);
    meter.feed(block, 480, 1, 48000, 145000);
    assert(meter.get(145000).underruns == 1 && meter.get(145000).longestGapUs == 25000);
    meter.feed(block, 480, 1, 48000, 155000);
    assert(meter.get(155000).underruns == 1);
    meter.silence(166000);
    meter.feed(block, 480, 1, 48000, 196000);
    assert(meter.get(196000).underruns == 2 && meter.get(196000).longestGapUs == 30000);
    meter.end();
    meter.begin();
    meter.arm(480);
    for (int64_t t = 100000; t <= 172000; t += 12000) meter.feed(block, 480, 1, 48000, t);
    assert(meter.get(172000).underruns == 1 && meter.get(172000).longestGapUs == 2000);
    meter.end();
    meter.begin();
    assert(meter.get(20).outputFrames==0 && meter.get(20).underruns==0 && meter.get(20).peakLevelQ15==0);
}
