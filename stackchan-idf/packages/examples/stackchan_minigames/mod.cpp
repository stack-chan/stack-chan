#include "../stackchan_jump/jump.hpp"
#include "../stackchan_catch/catch.hpp"

namespace {
using namespace stackchan;
Status setup(StackchanContext& ctx) {
    auto result=jump::setup(ctx);
    return result.isOk() ? catching::setup(ctx) : result;
}
Status create(StackchanContext& ctx,uint16_t id) {
    return id==jump::handle ? jump::create(ctx,id) : catching::create(ctx,id);
}
Status dispose(StackchanContext& ctx,uint16_t id) {
    return id==jump::handle ? jump::dispose(ctx,id) : catching::dispose(ctx,id);
}
Status frame(StackchanContext& ctx,uint16_t id) {
    return id==jump::handle ? jump::frame(ctx,id) : catching::frame(ctx,id);
}
Status touch(StackchanContext& ctx,uint16_t x,uint16_t y) {
    return jump::active ? jump::touch(ctx,x,y) : catching::touch(ctx,x,y);
}
constexpr Mod mod{nullptr,setup,nullptr,nullptr,nullptr,nullptr,create,dispose,nullptr,frame,touch};
}
STACKCHAN_MOD(mod)
