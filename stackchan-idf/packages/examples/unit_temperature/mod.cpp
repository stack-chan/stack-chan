#include "stackchan/mod.hpp"
#include "stackchan/units_abi.h"
namespace {
using namespace stackchan;
bool visible;
char message[62];
char* append(char* out,const char* text) {
    while(*text) *out++=*text++;return out;
}
char* number(char* out,int n) {
    if(n<0) {*out++='-';n=-n;}
    int whole=n/100;
    if(whole>=100) *out++=char('0'+whole/100);
    if(whole>=10) *out++=char('0'+(whole/10)%10);
    *out++=char('0'+whole%10);*out++='.';*out++=char('0'+(n/10)%10);*out++=char('0'+n%10);
    return out;
}
Status setup(StackchanContext& ctx) {visible=false;return ctx.lifecycle.schedule(3000);}
Status next(StackchanContext& ctx) {
    if(visible) {
        visible=false;
        auto result=ctx.ui.hideBalloon();
        return result.isErr() ? result : ctx.lifecycle.schedule(50000);
    }
    sc_sht3x_sample sample{};
    if(stackchan_call(SC_SHT3X_SAMPLE,&sample,sizeof(sample))!=SC_OK) sample={};
    char* out=append(message,"Temperature: ");
    if(sample.valid&1) out=append(number(out,sample.temperature_centi)," C");else out=append(out,"--");
    out=append(out,"\nHumidity: ");
    if(sample.valid&2) out=append(number(out,sample.humidity_centi)," %");else out=append(out,"--");
    ShowBalloonOptions opts;opts.top=10;opts.right=20;opts.width=200;
    auto result=ctx.ui.showBalloon(Text(message,out-message),opts);
    if(result.isErr()) return result;
    visible=true;return ctx.lifecycle.schedule(10000);
}
Status close(StackchanContext& ctx){return visible ? ctx.ui.hideBalloon() : Status::ok({});}
constexpr Mod mod{nullptr,setup,nullptr,close,nullptr,next};
}
STACKCHAN_MOD(mod)
