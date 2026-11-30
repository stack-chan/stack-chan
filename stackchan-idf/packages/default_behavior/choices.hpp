#pragma once
#include "stackchan/mod.hpp"

namespace default_behavior {
using stackchan::Text;
constexpr Text faceList[3][5]{
    {
        "[*] シンプル\n[ ] いぬ\n[ ] 画像\n[ ] ジト目\n[ ] Deal with it",
        "[ ] シンプル\n[*] いぬ\n[ ] 画像\n[ ] ジト目\n[ ] Deal with it",
        "[ ] シンプル\n[ ] いぬ\n[*] 画像\n[ ] ジト目\n[ ] Deal with it",
        "[ ] シンプル\n[ ] いぬ\n[ ] 画像\n[*] ジト目\n[ ] Deal with it",
        "[ ] シンプル\n[ ] いぬ\n[ ] 画像\n[ ] ジト目\n[*] Deal with it",
    },
    {
        "[*] Simple\n[ ] Dog\n[ ] Image\n[ ] Jitome\n[ ] Deal with it",
        "[ ] Simple\n[*] Dog\n[ ] Image\n[ ] Jitome\n[ ] Deal with it",
        "[ ] Simple\n[ ] Dog\n[*] Image\n[ ] Jitome\n[ ] Deal with it",
        "[ ] Simple\n[ ] Dog\n[ ] Image\n[*] Jitome\n[ ] Deal with it",
        "[ ] Simple\n[ ] Dog\n[ ] Image\n[ ] Jitome\n[*] Deal with it",
    },
    {
        "[*] 简洁\n[ ] 狗\n[ ] 图像\n[ ] Jitome\n[ ] Deal with it",
        "[ ] 简洁\n[*] 狗\n[ ] 图像\n[ ] Jitome\n[ ] Deal with it",
        "[ ] 简洁\n[ ] 狗\n[*] 图像\n[ ] Jitome\n[ ] Deal with it",
        "[ ] 简洁\n[ ] 狗\n[ ] 图像\n[*] Jitome\n[ ] Deal with it",
        "[ ] 简洁\n[ ] 狗\n[ ] 图像\n[ ] Jitome\n[*] Deal with it",
    },
};
constexpr Text moodList[3][6]{
    {
        "[*] うれしい\n[ ] 怒り\n[ ] 悲しい\n[ ] 暑い\n[ ] 眠い\n[ ] 通常",
        "[ ] うれしい\n[*] 怒り\n[ ] 悲しい\n[ ] 暑い\n[ ] 眠い\n[ ] 通常",
        "[ ] うれしい\n[ ] 怒り\n[*] 悲しい\n[ ] 暑い\n[ ] 眠い\n[ ] 通常",
        "[ ] うれしい\n[ ] 怒り\n[ ] 悲しい\n[*] 暑い\n[ ] 眠い\n[ ] 通常",
        "[ ] うれしい\n[ ] 怒り\n[ ] 悲しい\n[ ] 暑い\n[*] 眠い\n[ ] 通常",
        "[ ] うれしい\n[ ] 怒り\n[ ] 悲しい\n[ ] 暑い\n[ ] 眠い\n[*] 通常",
    },
    {
        "[*] Happy\n[ ] Angry\n[ ] Sad\n[ ] Hot\n[ ] Sleepy\n[ ] Neutral",
        "[ ] Happy\n[*] Angry\n[ ] Sad\n[ ] Hot\n[ ] Sleepy\n[ ] Neutral",
        "[ ] Happy\n[ ] Angry\n[*] Sad\n[ ] Hot\n[ ] Sleepy\n[ ] Neutral",
        "[ ] Happy\n[ ] Angry\n[ ] Sad\n[*] Hot\n[ ] Sleepy\n[ ] Neutral",
        "[ ] Happy\n[ ] Angry\n[ ] Sad\n[ ] Hot\n[*] Sleepy\n[ ] Neutral",
        "[ ] Happy\n[ ] Angry\n[ ] Sad\n[ ] Hot\n[ ] Sleepy\n[*] Neutral",
    },
    {
        "[*] 开心\n[ ] 生气\n[ ] 悲伤\n[ ] 炎热\n[ ] 困倦\n[ ] 普通",
        "[ ] 开心\n[*] 生气\n[ ] 悲伤\n[ ] 炎热\n[ ] 困倦\n[ ] 普通",
        "[ ] 开心\n[ ] 生气\n[*] 悲伤\n[ ] 炎热\n[ ] 困倦\n[ ] 普通",
        "[ ] 开心\n[ ] 生气\n[ ] 悲伤\n[*] 炎热\n[ ] 困倦\n[ ] 普通",
        "[ ] 开心\n[ ] 生气\n[ ] 悲伤\n[ ] 炎热\n[*] 困倦\n[ ] 普通",
        "[ ] 开心\n[ ] 生气\n[ ] 悲伤\n[ ] 炎热\n[ ] 困倦\n[*] 普通",
    },
};
constexpr Text handList[3][4]{
    {
        "[*] 無し\n[ ] グーチョキパー\n[ ] 拍手\n[ ] 考え中",
        "[ ] 無し\n[*] グーチョキパー\n[ ] 拍手\n[ ] 考え中",
        "[ ] 無し\n[ ] グーチョキパー\n[*] 拍手\n[ ] 考え中",
        "[ ] 無し\n[ ] グーチョキパー\n[ ] 拍手\n[*] 考え中",
    },
    {
        "[*] None\n[ ] Rock paper scissors\n[ ] Clap\n[ ] Thinking",
        "[ ] None\n[*] Rock paper scissors\n[ ] Clap\n[ ] Thinking",
        "[ ] None\n[ ] Rock paper scissors\n[*] Clap\n[ ] Thinking",
        "[ ] None\n[ ] Rock paper scissors\n[ ] Clap\n[*] Thinking",
    },
    {
        "[*] 无\n[ ] 石头剪刀布\n[ ] 拍手\n[ ] 思考",
        "[ ] 无\n[*] 石头剪刀布\n[ ] 拍手\n[ ] 思考",
        "[ ] 无\n[ ] 石头剪刀布\n[*] 拍手\n[ ] 思考",
        "[ ] 无\n[ ] 石头剪刀布\n[ ] 拍手\n[*] 思考",
    },
};
constexpr Text colorList[3][2]{
    {
        "[*] 白\n[ ] 黒",
        "[ ] 白\n[*] 黒",
    },
    {
        "[*] White\n[ ] Black",
        "[ ] White\n[*] Black",
    },
    {
        "[*] 白色\n[ ] 黑色",
        "[ ] 白色\n[*] 黑色",
    },
};
} // namespace default_behavior
