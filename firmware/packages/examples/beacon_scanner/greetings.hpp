#pragma once
#include "stackchan/mod.hpp"
namespace greetings {
constexpr sc_beacon packet{
    0x004c, 0,
    0,      {0xcf, 0xfd, 0x85, 0xbb, 0x67, 0xe0, 0x9c, 0xd4, 0xb2, 0xd0, 0xbe, 0x5a, 0x7e, 0xca, 0xc9, 0x15},
    -40,    0};
constexpr stackchan::Text hello[]{"おはよー！", "やっほー！", "おはようございます！"};
constexpr stackchan::Text bye[]{"ばいばーい！", "またね！", "さよなら！"};
inline stackchan::Text phrase(unsigned command, unsigned variation) {
    return (command == 1 ? hello : bye)[variation % 3];
}
} // namespace greetings
