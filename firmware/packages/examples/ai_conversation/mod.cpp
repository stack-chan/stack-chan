#include "live/mode.hpp"
#include "ptt/mode.hpp"

namespace {
using namespace stackchan;
// Select once per launch. Only the chosen mode owns input, timers and audio.
constexpr char modeKey[] = "conversation-mode";
constexpr DrawerChoices<3> modes{
    {{220, "conversation-mode", "AI 会話", ""}, SC_DRAWER_CHOICE, 0, 3, "off"},
    {{"off", "選択", 0, 0}, {"ptt", "押して話す", 0, 0}, {"live", "Live WebRTC", 0, 0}}};

Status start(StackchanContext& ctx) {
    return ctx.ui.addDrawerItem(modes);
}
Status selectMode(StackchanContext& ctx, uint16_t id, Text value);
constexpr Mod picker{.onContextCreated = start, .onDrawerSelection = selectMode};
const Mod* selected = &picker;

Status selectMode(StackchanContext& ctx, uint16_t id, Text value) {
    if (id != 220)
        return Status::err(SC_INVALID);
    if (value.size == 3 && !__builtin_memcmp(value.data, "ptt", 3))
        selected = &ai_stackchan::mod;
    else if (value.size == 4 && !__builtin_memcmp(value.data, "live", 4)) {
        static_assert(sizeof(live::DecisionMode) <= sizeof(ai_stackchan::App));
        static_assert(alignof(live::DecisionMode) <= alignof(ai_stackchan::App));
        live_app::reactions = new (voice::PipelineStorage{ai_stackchan::storage}) live::DecisionMode{};
        selected = &live_app::mod;
    } else
        return Status::ok({});
    ctx.ui.removeDrawerButton(modeKey);
    return selected->onContextCreated(ctx);
}
} // namespace
STACKCHAN_MOD(*selected)
