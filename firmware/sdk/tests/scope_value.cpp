#include "stackchan/mod.hpp"
#include <cassert>

using namespace stackchan;

namespace {
int log[8]{};
unsigned writes{};

struct Handle {
    int value{};
    explicit Handle(int id = 0) : value(id) {}
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    Handle(Handle&& other) noexcept : value(other.value) { other.value = 0; }
    Handle& operator=(Handle&& other) noexcept {
        assert(!value);
        value = other.value;
        other.value = 0;
        return *this;
    }
    void close() {
        assert(value && writes < 8);
        log[writes++] = value;
        value = 0;
    }
    Status stop() {
        close();
        return Status::ok({});
    }
};

enum class DomainError : uint8_t { failed, unavailable };

struct CloseHook {
    ModScope<3>* scope{};
    Handle* delayed{};
    void close() {
        auto result = scope->acquire(*delayed, []() -> Result<Handle> {
            assert(false && "closing acquire must not run open");
            return Result<Handle>::ok(Handle{99});
        });
        assert(result.error() == SC_UNAVAILABLE);
    }
};
} // namespace

int main() {
    Handle first, second, delayed;
    ModScope<3> scope;
    CloseHook hook{&scope, &delayed};
    bool skipped = true;

    auto outcome = withResourceScope(scope, [&](auto& tx) {
        return tx.acquire(first, [] { return Result<Handle>::ok(Handle{1}); })
            .andThen([&] {
                return tx.template acquire<&Handle::stop>(second,
                                                          [] { return Result<Handle>::ok(Handle{2}); });
            })
            .andThen([&] {
                auto duplicate = tx.acquire(first, []() -> Result<Handle> {
                    assert(false && "duplicate slot must not be reopened");
                    return Result<Handle>::ok(Handle{90});
                });
                assert(duplicate.error() == SC_BUSY);
                return tx.acquire(hook, [&] { return Result<CloseHook>::ok(hook); });
            })
            .andThen([&] {
                auto full = tx.acquire(delayed, []() -> Result<Handle> {
                    assert(false && "full scope must not run open");
                    return Result<Handle>::ok(Handle{90});
                });
                assert(full.error() == SC_LIMIT);
                return Status::err(SC_IO);
            })
            .andThen([&] {
                skipped = false;
                return Status::ok({});
            });
    });
    assert(outcome.error() == SC_IO && skipped && delayed.value == 0);
    assert(!first.value && !second.value && writes == 2 && log[0] == 2 && log[1] == 1);
    scope.close();
    assert(writes == 2);

    ModScope<1> reentrant;
    auto result = reentrant.acquire(
        first,
        [&] {
            reentrant.close();
            return Result<Handle, DomainError>::ok(Handle{3});
        },
        [](sc_status result) {
            assert(result == SC_UNAVAILABLE);
            return DomainError::unavailable;
        });
    assert(result.isErr() && result.error() == DomainError::unavailable);
    assert(!first.value && writes == 3 && log[2] == 3);

    ModScope<1> failed;
    auto notOpened = failed.acquire(
        first, [] { return Result<Handle, DomainError>::err(DomainError::failed); },
        [](sc_status) { return DomainError::unavailable; });
    assert(notOpened.error() == DomainError::failed);
    failed.close();
    assert(writes == 3);

    auto value = Result<Handle>::ok(Handle{4}).andThen([](Handle resource) {
        resource.close();
        return Status::ok({});
    });
    assert(value.isOk() && writes == 4 && log[3] == 4);
}
