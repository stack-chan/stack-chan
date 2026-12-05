#include "stackchan/mod.hpp"

namespace {
using namespace stackchan;
enum class DomainError { missing, full };
using Acquired = Result<UI*, DomainError>;
using Scope = ModScope<2>;
struct Context { Scope& scope; UI& ui; bool rejectedWhileClosing{}; };
void first(void* p) { static_cast<UI*>(p)->addEffect("first"); }
void nested(void* p) { static_cast<UI*>(p)->addEffect("nested"); }
void second(void* p) {
    auto& ctx = *static_cast<Context*>(p);
    ctx.ui.addEffect("second");
    ctx.scope.close();
    auto late = ctx.scope.acquire([&] {
        ctx.ui.addEffect("unexpected open");
        return Result<UI*>::ok(&ctx.ui);
    }, nested);
    ctx.rejectedWhileClosing = late.isErr() && late.error() == SC_UNAVAILABLE;
    ctx.scope.own(nested, &ctx.ui);
}

struct EffectLease {
    UI* ui;
    Text key;
    Status close() const { return ui->addEffect(key); }
};

Status run(StackchanContext& ctx) {
    Scope scope;
    Context cleanup{scope, ctx.ui};
    auto mapError = [](sc_status) { return DomainError::full; };
    auto transaction = withResourceScope(scope, [&](Scope& active) {
        return active.acquire([&]{ return Acquired::ok(&ctx.ui); },first,mapError)
            .andThen([&](UI* ui) { return active.own(second,&cleanup).mapErr(mapError).map([&](Unit){ return ui; }); })
            .andThen([&](UI*) {
                return active.acquire([] { return ensure(static_cast<UI*>(nullptr), [] { return DomainError::missing; }); },
                    first,mapError);
            }).andThen([&](UI* ui) {
                ui->addEffect("unexpected");
                return Acquired::ok(ui);
            });
    });
    scope.close();
    const bool expected = transaction.match([](UI*) {return false;}, [](DomainError e){return e == DomainError::missing;});
    if (!expected || !cleanup.rejectedWhileClosing) return Status::err(SC_IO);
    scope.own([](void* p){ static_cast<UI*>(p)->addEffect("late"); }, &ctx.ui);
    auto late = scope.acquire([&]{ return Result<UI*>::ok(&ctx.ui); },nested);
    if (late.isOk() || late.error() != SC_UNAVAILABLE) return Status::err(SC_IO);

    ModScope<1> limited;
    limited.own(first,&ctx.ui);
    auto overflow = limited.acquire([&]{ return Acquired::ok(&ctx.ui); },nested,mapError);
    limited.close();
    if (!overflow.isErr() || overflow.error() != DomainError::full)
        return Status::err(SC_IO);

    Scope typed;
    EffectLease firstValue{}, secondValue{};
    auto acquired = withResourceScope(typed, [&](Scope& active) {
        return active.acquire(firstValue, [&] { return Result<EffectLease>::ok({&ctx.ui, "value first"}); })
            .andThen([&] {
                return active.acquire(secondValue,
                                      [&] { return Result<EffectLease>::ok({&ctx.ui, "value second"}); });
            })
            .andThen([] { return Status::err(SC_IO); });
    });
    return acquired.error() == SC_IO ? Status::ok({}) : Status::err(SC_IO);
}
constexpr Mod mod{nullptr,run,nullptr,nullptr};
}
STACKCHAN_MOD(mod)
