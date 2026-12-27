#include "../neck_trajectory.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>

static void targets() {
    constexpr double turn = 0.16;
    const int us[] = {0, 37000, 100000, 200000, 271000, 400000, 560000};
    const int expected[] = {0, 13135411, 80000000, 160000000, 115195134, 0, 0};
    for (unsigned i = 0; i < sizeof(us) / sizeof(*us); ++i) {
        const bool returning = us[i] >= 200000;
        const double position = sc_neck_target_rad(returning ? turn : 0., returning ? 0. : turn,
                                                   us[i] - (returning ? 200000 : 0), 200000);
        const auto nrad = std::lround(position * 1e9);
        std::printf("%d us = %ld nrad\n", us[i], nrad);
        if (std::abs(nrad - expected[i]) > 1)
            std::abort();
    }
    if (sc_neck_target_rad(.1, .2, -1, 100) != .1 || sc_neck_target_rad(.1, .2, 0, 0) != .2)
        std::abort();
    std::puts("neck targets passed");
}

#ifdef ESP_PLATFORM
extern "C" void app_main() {
    targets();
}
#else
int main() {
    targets();
}
#endif
