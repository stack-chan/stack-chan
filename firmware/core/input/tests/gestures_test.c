#include "../gestures.h"
#include <assert.h>
#include <limits.h>

static void test_panel_tap_and_swipe(void) {
    struct sc_panel_state state;
    struct sc_panel_event ev;

    sc_panel_init(&state, NULL);

    /* Idle with no touch */
    ev = sc_panel_update(&state, 0, 0, 0, 10);
    assert(ev.code == SC_PANEL_EVENT_NONE);
    assert(ev.position == 0);
    assert(ev.intensity == 0);

    /* Press + slight wobble + release -> tap */
    ev = sc_panel_update(&state, 0, 1, 0, 100);
    assert(ev.code == SC_PANEL_EVENT_PRESS);
    assert(ev.position == 0);
    assert(ev.intensity == 1);

    ev = sc_panel_update(&state, 0, 6, 1, 250);
    assert(ev.code == SC_PANEL_EVENT_NONE);
    assert(ev.position == 14);
    assert(ev.intensity == 6);

    ev = sc_panel_update(&state, 0, 0, 0, 400);
    assert(ev.code == SC_PANEL_EVENT_RELEASE);
    assert(ev.is_tap == 1);
    assert(ev.tap_duration_ms == 300);
    assert(ev.tap_max_movement == 14);
    assert(ev.tap_position == 0);

    /* Long press -> release without tap */
    ev = sc_panel_update(&state, 0, 2, 0, 1000);
    assert(ev.code == SC_PANEL_EVENT_PRESS);
    ev = sc_panel_update(&state, 0, 0, 0, 1301);
    assert(ev.code == SC_PANEL_EVENT_RELEASE);
    assert(ev.is_tap == 0);

    /* Drifting press (movement 16 > 15) -> release without tap */
    ev = sc_panel_update(&state, 0, 1, 0, 2000);
    assert(ev.code == SC_PANEL_EVENT_PRESS);
    ev = sc_panel_update(&state, 0, 5, 1, 2050);
    assert(ev.code == SC_PANEL_EVENT_NONE);
    ev = sc_panel_update(&state, 0, 0, 0, 2100);
    assert(ev.code == SC_PANEL_EVENT_RELEASE);
    assert(ev.is_tap == 0);

    /* Forward swipe -> no repeat -> release without tap */
    ev = sc_panel_update(&state, 3, 0, 0, 3000);
    assert(ev.code == SC_PANEL_EVENT_PRESS);
    assert(ev.position == -100);
    ev = sc_panel_update(&state, 0, 0, 3, 3040);
    assert(ev.code == SC_PANEL_EVENT_FORWARD_SWIPE);
    assert(ev.position == 100);
    ev = sc_panel_update(&state, 0, 2, 0, 3080);
    assert(ev.code == SC_PANEL_EVENT_NONE);
    ev = sc_panel_update(&state, 0, 0, 0, 3120);
    assert(ev.code == SC_PANEL_EVENT_RELEASE);
    assert(ev.is_tap == 0);

    /* Backward swipe */
    ev = sc_panel_update(&state, 0, 0, 2, 4000);
    assert(ev.code == SC_PANEL_EVENT_PRESS);
    ev = sc_panel_update(&state, 2, 0, 0, 4050);
    assert(ev.code == SC_PANEL_EVENT_BACKWARD_SWIPE);
    ev = sc_panel_update(&state, 0, 0, 0, 4100);
    assert(ev.code == SC_PANEL_EVENT_RELEASE);
    assert(ev.is_tap == 0);

    /* Wrap-safe uint32_t tap duration */
    ev = sc_panel_update(&state, 0, 2, 0, UINT32_MAX - 60u);
    assert(ev.code == SC_PANEL_EVENT_PRESS);
    ev = sc_panel_update(&state, 0, 0, 0, 9u);
    assert(ev.code == SC_PANEL_EVENT_RELEASE);
    assert(ev.is_tap == 1);
    assert(ev.tap_duration_ms == 70u);

    /* Reset mid-touch returns to IDLE and preserves custom config */
    {
        struct sc_panel_gesture_config cfg;
        sc_panel_config_default(&cfg);
        cfg.touch_threshold = 2;
        sc_panel_init(&state, &cfg);
        assert(sc_panel_update(&state, 1, 0, 0, 10).code == SC_PANEL_EVENT_NONE);
        assert(sc_panel_update(&state, 2, 0, 0, 20).code == SC_PANEL_EVENT_PRESS);
        sc_panel_reset(&state);
        assert(state.phase == SC_PANEL_IDLE);
        assert(sc_panel_update(&state, 1, 0, 0, 30).code == SC_PANEL_EVENT_NONE);
        assert(sc_panel_update(&state, 2, 0, 0, 40).code == SC_PANEL_EVENT_PRESS);
    }
}

static void test_imu_shake_and_gyro(void) {
    struct sc_imu_state state;
    struct sc_imu_config cfg;
    uint32_t i;

    /* Default config: accel shake + refractory + wrap-safe refractory */
    sc_imu_init(&state, NULL);
    assert(sc_imu_update(&state, 1, 0.0f, 9.0f, 0.0f, 0, 0.0f, 0.0f, 0.0f, 0u) == SC_IMU_EVENT_NONE);
    for (i = 1; i < 10; ++i) {
        float y = (i % 2u) ? 14.0f : 9.0f;
        assert(sc_imu_update(&state, 1, 0.0f, y, 0.0f, 0, 0.0f, 0.0f, 0.0f, i * 100u) == SC_IMU_EVENT_NONE);
    }
    assert(sc_imu_update(&state, 1, 0.0f, 9.0f, 0.0f, 0, 0.0f, 0.0f, 0.0f, 1000u) == SC_IMU_EVENT_SHAKE);

    /* Refractory period suppresses until 2500ms */
    for (i = 11; i < 25; ++i) {
        float y = (i % 2u) ? 14.0f : 9.0f;
        assert(sc_imu_update(&state, 1, 0.0f, y, 0.0f, 0, 0.0f, 0.0f, 0.0f, i * 100u) == SC_IMU_EVENT_NONE);
    }
    assert(sc_imu_update(&state, 1, 0.0f, 14.0f, 0.0f, 0, 0.0f, 0.0f, 0.0f, 2500u) == SC_IMU_EVENT_SHAKE);

    /* Gyro shake is OFF by default even with 15 strong gyro samples */
    sc_imu_init(&state, NULL);
    for (i = 0; i < 15; ++i) {
        assert(sc_imu_update(&state, 0, 0.0f, 0.0f, 0.0f, 1, 5.0f, 0.0f, 0.0f, i * 100u) ==
               SC_IMU_EVENT_NONE);
    }

    /* Gyro shake ON when explicitly configured */
    sc_imu_config_default(&cfg);
    cfg.detect_gyro_shake = 1;
    cfg.consecutive_samples = 5;
    sc_imu_init(&state, &cfg);
    for (i = 0; i < 4; ++i) {
        assert(sc_imu_update(&state, 0, 0.0f, 0.0f, 0.0f, 1, 3.0f, 0.0f, 0.0f, i * 100u) ==
               SC_IMU_EVENT_NONE);
    }
    assert(sc_imu_update(&state, 0, 0.0f, 0.0f, 0.0f, 1, 3.0f, 0.0f, 0.0f, 400u) == SC_IMU_EVENT_SHAKE);

    /* Reset clears refractory and counters while preserving config */
    sc_imu_reset(&state);
    for (i = 0; i < 4; ++i) {
        assert(sc_imu_update(&state, 0, 0.0f, 0.0f, 0.0f, 1, 4.0f, 0.0f, 0.0f, 500u + i * 10u) ==
               SC_IMU_EVENT_NONE);
    }
    assert(sc_imu_update(&state, 0, 0.0f, 0.0f, 0.0f, 1, 4.0f, 0.0f, 0.0f, 540u) == SC_IMU_EVENT_SHAKE);
}

static void test_imu_posture(void) {
    struct sc_imu_state state;
    const float poses[5][3] = {{0.0f, 0.0f, -9.8f},
                               {0.0f, 0.0f, 9.8f},
                               {9.8f, 0.0f, 0.0f},
                               {-9.8f, 0.0f, 0.0f},
                               {0.0f, -9.8f, 0.0f}};
    const uint32_t expected[5] = {SC_IMU_EVENT_FALLEN_FORWARD, SC_IMU_EVENT_FALLEN_BACKWARD,
                                  SC_IMU_EVENT_FALLEN_LEFT, SC_IMU_EVENT_FALLEN_RIGHT,
                                  SC_IMU_EVENT_UPSIDE_DOWN};
    uint32_t ticks = 0;
    uint32_t i;

    sc_imu_init(&state, NULL);
    for (i = 0; i < 5; ++i) {
        ++ticks;
        assert(sc_imu_update(&state, 1, poses[i][0], poses[i][1], poses[i][2], 0, 0.0f, 0.0f, 0.0f, ticks) ==
               SC_IMU_EVENT_NONE);
        ++ticks;
        assert(sc_imu_update(&state, 1, poses[i][0], poses[i][1], poses[i][2], 0, 0.0f, 0.0f, 0.0f, ticks) ==
               SC_IMU_EVENT_NONE);
        ++ticks;
        assert(sc_imu_update(&state, 1, poses[i][0], poses[i][1], poses[i][2], 0, 0.0f, 0.0f, 0.0f, ticks) ==
               expected[i]);
        ++ticks;
        assert(sc_imu_update(&state, 1, poses[i][0], poses[i][1], poses[i][2], 0, 0.0f, 0.0f, 0.0f, ticks) ==
               SC_IMU_EVENT_NONE);
    }

    /* Returning upright emits NONE, then fallenLeft emits again */
    for (i = 0; i < 3; ++i) {
        ++ticks;
        assert(sc_imu_update(&state, 1, 0.0f, 9.8f, 0.0f, 0, 0.0f, 0.0f, 0.0f, ticks) == SC_IMU_EVENT_NONE);
    }
    ++ticks;
    assert(sc_imu_update(&state, 1, 9.8f, 0.0f, 0.0f, 0, 0.0f, 0.0f, 0.0f, ticks) == SC_IMU_EVENT_NONE);
    ++ticks;
    assert(sc_imu_update(&state, 1, 9.8f, 0.0f, 0.0f, 0, 0.0f, 0.0f, 0.0f, ticks) == SC_IMU_EVENT_NONE);
    ++ticks;
    assert(sc_imu_update(&state, 1, 9.8f, 0.0f, 0.0f, 0, 0.0f, 0.0f, 0.0f, ticks) ==
           SC_IMU_EVENT_FALLEN_LEFT);
}

int main(void) {
    test_panel_tap_and_swipe();
    test_imu_shake_and_gyro();
    test_imu_posture();
    return 0;
}
