#include "catch.hpp"
constexpr stackchan::Mod mod{nullptr, catching::setup, nullptr,          nullptr,
                             nullptr, nullptr,         catching::create, catching::dispose,
                             nullptr, catching::frame, catching::touch};
STACKCHAN_MOD(mod)
