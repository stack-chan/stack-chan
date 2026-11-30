#include "stackchan/stackchan_voice_tts.hpp"
namespace {
using namespace stackchan;
struct Line { Text text; Text koe{}; };
constexpr Line lines[]{
#include "lines.inc"
};
voice::StackchanVoiceTTS provider;
voice::Synthesis* speech{};
bool leased{};
#ifdef STACKCHAN_MONOLOGUE_ORDERED
unsigned nextLine{};
#else
uint32_t randomState{};
#endif
StackchanContext* context{};
Status stop(StackchanContext& ctx) {
    if(speech) speech->close();
    speech=nullptr;
    if(!leased) return Status::ok({});
    leased=false;
    return ctx.audio.speaker.runtime.release();
}
Status speak(StackchanContext& ctx) {
    if(leased) return Status::ok({});
#ifdef STACKCHAN_MONOLOGUE_ORDERED
    if(nextLine==sizeof(lines)/sizeof(lines[0]))return Status::ok({});
    const unsigned selected=nextLine++;
#else
    if(!randomState) {
        auto frames=ctx.ui.renderedFrames();
        randomState=1+(frames.isOk() ? frames.value():0);
    }
    randomState^=randomState<<13;randomState^=randomState>>17;randomState^=randomState<<5;
    const unsigned selected=randomState%(sizeof(lines)/sizeof(lines[0]));
#endif
    auto result=ctx.audio.speaker.runtime.acquire({100,2048});
    if(result.isErr()) return result;
    leased=true;
    const auto& line=lines[selected];
    auto opened=line.koe.size ? provider.openKoe({"cute",{24000,1}}) : provider.open({"cute",{24000,1}});
    if(opened.isOk()) speech=opened.value();
    if(!speech || speech->write(line.koe.size ? line.koe : line.text).isErr() || speech->endInput().isErr())
        result=Status::err(SC_IO);
    else result=ctx.lifecycle.schedule(1);
    if(result.isErr()) stop(ctx);
    return result;
}
void button(const InputEvent& e) {if(e.pressed) speak(*context);}
Status setup(StackchanContext& ctx) {
    context=&ctx;
    auto available=ctx.input.button.a.available();
    if(available.isErr()) return Status::err(available.error());
    return available.value() ? ctx.input.button.a.onEvent(button):Status::ok({});
}
Status pump(StackchanContext& ctx) {
    if(!speech) return Status::ok({});
    voice::MonoPcm<768> frame;frame.sampleRate=24000;
    auto pcm=speech->output().read(frame.samples,768);
    if(pcm.isOk() && !pcm.value()) return stop(ctx);
    auto result=pcm.isOk() ? ctx.audio.speaker.write(frame,pcm.value()):Status::err(SC_IO);
    if(result.isOk()) result=ctx.lifecycle.schedule(1);
    if(result.isErr()) stop(ctx);
    return result;
}
constexpr Mod mod{nullptr,setup,speak,stop,nullptr,pump};
}
STACKCHAN_MOD(mod)
