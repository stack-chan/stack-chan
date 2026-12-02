#pragma once
#include "game.hpp"
#include "stackchan/mod.hpp"

namespace jump {
constexpr uint16_t rgb(unsigned color) {
    return ((color >> 8) & 0xf800) | ((color >> 5) & 0x07e0) | ((color >> 3) & 0x001f);
}

class Scene {
    static constexpr auto background = rgb(0xf7f3df), ground = rgb(0x29323c);
    static constexpr auto obstacle = rgb(0x397b44), cloud = rgb(0xffffff), accent = rgb(0xdc5b45);
    static constexpr unsigned obstacleStart = 8, player = 13, scoreStart = 14;
    struct Digit {
        sc_mini_draw rects[15]{};
        unsigned count{};
    };
    struct ScoreDigits {
        Digit digits[3][10]{};
        constexpr ScoreDigits() {
            constexpr uint16_t masks[]{0b111101101101111,0b010110010010111,0b111001111100111,
                0b111001111001111,0b101101111001001,0b111100111001111,0b111100111101111,
                0b111001001001001,0b111101111101111,0b111101111001111};
            for (int place=0; place<3; ++place)
                for (int value=0; value<10; ++value) {
                    auto& digit = digits[place][value];
                    for (int bit=0; bit<15; ++bit) {
                        if (!(masks[value] & (1 << (14-bit)))) continue;
                        const int x = Game::width - 34 + place*10 + (bit%3)*2;
                        digit.rects[digit.count++] = {SC_MINI_RECT,255,int16_t(x),int16_t(12+(bit/3)*2),2,2,ground};
                    }
                }
        }
    };
    unsigned lastScore = UINT32_MAX;
    int lastOverlay = -1;

    void updateScore(unsigned score, int overlay) {
        static constexpr ScoreDigits scoreDigits;
        static constexpr sc_mini_draw hint[] = {
            {0,255,17,31,4,18,accent}, {0,255,11,31,16,4,accent}, {0,255,14,27,10,4,accent},
            {0,255,17,23,4,4,accent}, {0,255,9,53,20,3,accent}
        };
        constexpr int x = (Game::width-112)/2, y = (Game::height-56)/2;
        static constexpr sc_mini_draw gameOver[] = {
            {0,230,0,0,Game::width,Game::height,background}, {0,255,x,y,112,56,ground},
            {0,255,x+3,y+3,106,3,accent}, {0,255,x+3,y+50,106,3,accent},
            {0,255,x+53,y+13,6,19,cloud}, {0,255,x+53,y+36,6,6,cloud},
            {0,255,x+18,y+25,18,4,accent}, {0,255,x+18,y+25,4,14,accent},
            {0,255,x+78,y+25,18,4,accent}, {0,255,x+92,y+15,4,14,accent}
        };
        unsigned count = scoreStart, divisor = 100;
        for (unsigned place=0; place<3; ++place,divisor/=10) {
            const auto& digit = scoreDigits.digits[place][score/divisor%10];
            stackchan::detail::copy(canvas.commands+count,digit.rects,digit.count*sizeof(sc_mini_draw));
            count += digit.count;
        }
        if (overlay==1) {
            stackchan::detail::copy(canvas.commands+count,hint,sizeof(hint));
            count += sizeof(hint)/sizeof(hint[0]);
        } else if (overlay==2) {
            stackchan::detail::copy(canvas.commands+count,gameOver,sizeof(gameOver));
            count += sizeof(gameOver)/sizeof(gameOver[0]);
        }
        canvas.header.count = count;
        lastScore = score;
        lastOverlay = overlay;
    }

public:
    stackchan::MiniAppCanvas<80> canvas{
        {0,0,background,0},
        {{0,255,208,28,48,8,cloud}, {0,255,218,20,28,8,cloud},
         {0,255,274,60,30,6,cloud}, {0,255,280,54,18,6,cloud},
         {0,255,0,Game::ground,Game::width,3,ground}, {0,255,24,Game::ground+8,18,2,ground},
         {0,255,116,Game::ground+10,26,2,ground}, {0,255,244,Game::ground+7,20,2,ground},
         {0,255,0,0,8,28,obstacle}, {0,255,0,0,6,8,obstacle}, {0,255,0,0,3,15,obstacle},
         {0,255,0,0,6,7,obstacle}, {0,255,0,0,3,14,obstacle},
         {SC_MINI_SPRITE,0,Game::playerX,0,32,32,0}}
    };

    void update(const Game& game, uint16_t handle) {
        canvas.header.handle = handle;
        auto* cactus = canvas.commands + obstacleStart;
        const auto x = game.obstacleX, w = game.obstacleWidth, y = Game::ground - game.obstacleHeight;
        cactus[0].x = x+(w-8)/2;
        cactus[0].y = y;
        cactus[0].height = game.obstacleHeight;
        cactus[1].x = cactus[2].x = x;
        cactus[1].y = cactus[2].y = cactus[4].y = y+10;
        cactus[3].x = x+w-6;
        cactus[3].y = y+17;
        cactus[4].x = x+w-3;
        canvas.commands[player].sprite = game.sprite();
        canvas.commands[player].y = game.playerY;
        const int overlay = game.gameOver ? 2 : game.hasJumped ? 0 : 1;
        if (game.score != lastScore || overlay != lastOverlay) updateScore(game.score,overlay);
    }
};
}
