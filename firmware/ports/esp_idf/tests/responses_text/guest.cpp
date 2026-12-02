#include "stackchan/responses_text.hpp"
namespace {
using namespace stackchan;
ai::ResponsesTextSession session;
char input[16388];
Status turn(StackchanContext& ctx) {
    int32_t n = stackchan_call(5000, input, sizeof(input));
    if (n < 0 || uint32_t(n) > sizeof(input))
        return Status::err(SC_IO);
    auto result = session.run(ctx, "oracle instructions", {input, uint32_t(n)});
    if (result.isErr()) {
        int32_t code = result.error();
        stackchan_call(5002, &code, sizeof(code));
    } else {
        auto v = result.value();
        stackchan_call(5001, const_cast<char*>(v.data), v.size);
    }
    return Status::ok({});
}
constexpr Mod mod{nullptr, nullptr, turn};
} // namespace
STACKCHAN_MOD(mod)
