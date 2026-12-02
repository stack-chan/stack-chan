#include "../playback_buffer.hpp"
#include "../playback_meter.hpp"

#include <cassert>
#include <vector>

using namespace stackchan::voice;

int main() {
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
