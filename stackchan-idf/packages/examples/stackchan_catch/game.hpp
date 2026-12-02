#pragma once
namespace catching {
enum class Phase { title, playing, gameOver };
enum Kind { screw, bubble, bomb, m5stack };
enum Speed { fast, steady, slow };
struct Spec {
    int lane;
    Kind kind;
    Speed speed;
};
struct Drop {
    Spec spec{};
    int step{}, delay{}, landing{};
    bool active{};
};
struct Game {
    Phase phase = Phase::title;
    int player = 1, score{}, misses{}, ticks{}, next{}, lastLanding = -3;
    Drop drops[2]{};
    static constexpr int delays[3][5] = {{1, 1, 1, 1, 1}, {1, 1, 2, 1, 1}, {2, 2, 2, 2, 1}};
    static constexpr Spec sequence[] = {{0, screw, slow},    {1, bubble, fast},   {2, bomb, steady},
                                        {0, m5stack, fast},  {1, screw, steady},  {2, bomb, fast},
                                        {0, bubble, steady}, {2, m5stack, fast},  {1, bomb, steady},
                                        {0, screw, fast},    {2, bubble, steady}, {1, m5stack, fast}};
    int interval() const {
        int ms = 600 - (score / 5) * 50;
        return ms < 250 ? 250 : ms;
    }
    void spawn() {
        if (drops[0].active && drops[1].active)
            return;
        const auto spec = sequence[next % 12];
        int landing = ticks;
        for (int n : delays[spec.speed])
            landing += n;
        if (drops[0].active || drops[1].active) {
            if (landing - lastLanding < 3)
                return;
            for (auto &other : drops)
                if (other.active && other.landing - landing < 3 && landing - other.landing < 3)
                    return;
        }
        drops[drops[0].active ? 1 : 0] = {spec, 0, delays[spec.speed][0], landing, true};
        ++next;
    }
    void start() {
        *this = Game{};
        phase = Phase::playing;
        spawn();
    }
    bool touch(unsigned x) {
        int direction = x < 107 ? -1 : x >= 214 ? 1 : 0;
        if (phase != Phase::playing) {
            if (direction)
                return false;
            start();
            return true;
        }
        if (!direction)
            return false;
        player += direction;
        if (player < 0)
            player = 0;
        else if (player > 2)
            player = 2;
        return true;
    }
    void step() {
        if (phase != Phase::playing)
            return;
        ++ticks;
        for (auto &drop : drops) {
            if (!drop.active || --drop.delay > 0)
                continue;
            if (drop.step < 4) {
                drop.delay = delays[drop.spec.speed][++drop.step];
                continue;
            }
            drop.active = false;
            lastLanding = ticks;
            bool caught = drop.spec.lane == player;
            if (drop.spec.kind != bomb && caught)
                ++score;
            if ((drop.spec.kind == bomb) == caught && ++misses == 3) {
                phase = Phase::gameOver;
                return;
            }
        }
        spawn();
    }
};
} // namespace catching
