#pragma once
#include "stackchan/media.hpp"

namespace web_radio {
using stackchan::Text;
struct Station {
    const char* key;
    const char* label;
    Text url;
};
#ifdef STACKCHAN_RADIO_FIXTURE
#define RADIO_URL(value) STACKCHAN_RADIO_FIXTURE value
#else
#define RADIO_URL(value) "http://ice2.somafm.com/" value
#endif
constexpr Station stations[] = {{"groovesalad", "Groove Salad", RADIO_URL("groovesalad-128-mp3")},
                                {"dronezone", "Drone Zone", RADIO_URL("dronezone-128-mp3")},
                                {"deepspaceone", "Deep Space One", RADIO_URL("deepspaceone-128-mp3")},
                                {"spacestation", "Space Station Soma", RADIO_URL("spacestation-128-mp3")},
                                {"secretagent", "Secret Agent", RADIO_URL("secretagent-128-mp3")},
                                {"beatblender", "Beat Blender", RADIO_URL("beatblender-128-mp3")},
                                {"indiepop", "Indie Pop Rocks!", RADIO_URL("indiepop-128-mp3")},
                                {"radioparadise", "Radio Paradise",
#ifdef STACKCHAN_RADIO_FIXTURE
                                 RADIO_URL("mp3-128")
#else
                                 "http://stream-tx1.radioparadise.com/mp3-128"
#endif
                                }};
#undef RADIO_URL
} // namespace web_radio
