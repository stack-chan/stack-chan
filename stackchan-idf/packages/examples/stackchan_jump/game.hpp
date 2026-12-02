#pragma once
#include <stdint.h>

namespace jump {
struct Game {
    static constexpr int width = 320, height = 196, playerX = 48, size = 32, ground = height - 18;
    int playerY = ground - size, velocity = 0;
    bool grounded = true, hasJumped = false, gameOver = false;
    int obstacleX = width + 72, obstacleWidth = 14, obstacleHeight = 28;
    unsigned spawnIndex = 1, animationTick = 0, animationFrame = 0, score = 0;
    int speed = 4;

    void touch() {
        if (gameOver) { *this = Game{}; return; }
        if (!grounded) return;
        hasJumped = true;
        grounded = false;
        velocity = -11;
        animationFrame = 0;
    }
    void step() {
        if (gameOver) return;
        if (!grounded) {
            playerY += ++velocity;
            if (playerY >= ground - size) {
                playerY = ground - size;
                velocity = 0;
                grounded = true;
            }
        }
        obstacleX -= speed;
        if (++animationTick == 3) {
            animationTick = 0;
            animationFrame = (animationFrame + 1) & 3;
        }
        if (obstacleX + obstacleWidth < 0) {
            ++score;
            speed = score >= 16 ? 8 : 4 + int(score >> 2);
            constexpr int widths[]{14,18,16,20,14}, heights[]{28,36,44,32,40};
            constexpr int gaps[]{88,120,104,144,112};
            obstacleX = width + gaps[spawnIndex];
            obstacleWidth = widths[spawnIndex];
            obstacleHeight = heights[spawnIndex];
            spawnIndex = (spawnIndex + 1) % 5;
            return;
        }
        gameOver = playerX + size - 5 > obstacleX && playerX + 6 < obstacleX + obstacleWidth &&
                   playerY + size - 2 > ground - obstacleHeight && playerY + 4 < ground;
    }
    unsigned sprite() const { return animationFrame + (grounded && !gameOver ? 0 : 4); }
};
}
