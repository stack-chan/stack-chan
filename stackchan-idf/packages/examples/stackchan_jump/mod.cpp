#include "jump.hpp"

constexpr stackchan::Mod mod{nullptr,jump::setup,nullptr,nullptr,nullptr,nullptr,
                             jump::create,jump::dispose,nullptr,jump::frame,jump::touch};
STACKCHAN_MOD(mod)
