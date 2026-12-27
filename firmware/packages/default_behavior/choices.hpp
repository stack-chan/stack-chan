#pragma once
#include "stackchan/mod.hpp"

namespace default_behavior {
using namespace stackchan;
struct ChoiceOption {
    Text value;
    Text labels[3];
    uint16_t color{};
};
constexpr ChoiceOption faceOptions[]{
    {"simple", {"シンプル", "Simple", "简洁"}},
    {"dog", {"いぬ", "Dog", "狗"}},
    {"image", {"画像", "Image", "图像"}},
    {"jitome", {"ジト目", "Jitome", "Jitome"}},
    {"deal-with-it", {"Deal with it", "Deal with it", "Deal with it"}},
};
constexpr ChoiceOption emotionOptions[]{
    {"0", {"通常", "Neutral", "普通"}}, {"3", {"うれしい", "Happy", "开心"}},
    {"1", {"怒り", "Angry", "生气"}},   {"2", {"悲しい", "Sad", "悲伤"}},
    {"7", {"暑い", "Hot", "炎热"}},     {"4", {"眠い", "Sleepy", "困倦"}},
};
constexpr ChoiceOption handOptions[]{
    {"none", {"無し", "None", "无"}},
    {"rock-paper-scissors", {"グーチョキパー", "Rock paper scissors", "石头剪刀布"}},
    {"clap", {"拍手", "Clap", "拍手"}},
    {"thinking", {"考え中", "Thinking", "思考"}},
};
constexpr ChoiceOption colorOptions[]{
    {"light", {"白", "White", "白色"}, 0xffff},
    {"dark", {"黒", "Black", "黑色"}, 0},
};
template <size_t N> bool copyChoiceText(char (&out)[N], Text text) {
    if (text.size >= N)
        return false;
    for (unsigned i = 0; i < text.size; ++i)
        out[i] = text.data[i];
    out[text.size] = 0;
    return true;
}
template <size_t N>
Status registerChoices(UI& ui, const DrawerButton& button, const ChoiceOption (&options)[N],
                       unsigned language, unsigned selected, uint8_t kind = SC_DRAWER_CHOICE) {
    static DrawerChoices<N> choices{};
    choices.item.button = button;
    choices.item.kind = kind;
    choices.item.count = N;
    if (!copyChoiceText(choices.item.value, options[selected].value))
        return Status::err(SC_LIMIT);
    for (size_t i = 0; i < N; ++i) {
        auto& out = choices.options[i];
        if (!copyChoiceText(out.value, options[i].value) ||
            !copyChoiceText(out.label, options[i].labels[language]))
            return Status::err(SC_LIMIT);
        out.has_color = kind == SC_DRAWER_SWATCH;
        out.color = options[i].color;
    }
    return ui.addDrawerItem(choices);
}
} // namespace default_behavior
