#pragma once

#include <functional>
#include <utility>
#include <variant>

namespace stackchan {

// Unit is the successful result of an operation with no return value.
struct Unit {};

template<class T, class E>
class Result {
    std::variant<T, E> data_;

    template<std::size_t I, class V>
    Result(std::in_place_index_t<I> index, V&& value)
        : data_(index, std::forward<V>(value)) {}

public:
    static Result ok(T value) { return Result(std::in_place_index<0>, std::move(value)); }
    static Result err(E error) { return Result(std::in_place_index<1>, std::move(error)); }

    bool isOk() const { return data_.index() == 0; }
    bool isErr() const { return !isOk(); }
    const T& value() const { return std::get<0>(data_); }
    const E& error() const { return std::get<1>(data_); }

    template<class F>
    auto map(F&& f) const {
        using Next = Result<std::decay_t<std::invoke_result_t<F, const T&>>, E>;
        return isOk() ? Next::ok(f(value())) : Next::err(error());
    }

    template<class F>
    auto mapErr(F&& f) const {
        using Next = Result<T, std::decay_t<std::invoke_result_t<F, const E&>>>;
        return isOk() ? Next::ok(value()) : Next::err(f(error()));
    }

    template<class F>
    auto andThen(F&& f) const {
        using Next = std::invoke_result_t<F, const T&>;
        return isOk() ? f(value()) : Next::err(error());
    }

    template<class OnOk, class OnErr>
    decltype(auto) match(OnOk&& onOk, OnErr&& onErr) const {
        if (isOk()) return onOk(value());
        return onErr(error());
    }
};

} // namespace stackchan
