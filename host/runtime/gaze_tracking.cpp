#include "gaze_tracking.hpp"
#include <esp_random.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <mutex>

namespace stackchan::motion {
namespace {
class Controller final : public Gaze {
    GazeState state_;
    std::mutex mutex_;
    TaskHandle_t task_{};
    void run() {
        for (;;) {
            int delay;
            {
                std::lock_guard lock(mutex_);
                delay = state_.tick(esp_timer_get_time() / 1000, 500u + esp_random() % 501u);
            }
            ulTaskNotifyTake(pdTRUE,
                             delay < 0 ? portMAX_DELAY : std::max<TickType_t>(1, pdMS_TO_TICKS(delay)));
        }
    }

public:
    Controller(ExpressionState &face, robot_io::Motion *motor) : state_(face, motor) {}
    bool lookAt(Point p) override {
        std::lock_guard lock(mutex_);
        if (!task_ && xTaskCreate([](void *self) { static_cast<Controller *>(self)->run(); },
                                  "stackchan-gaze", 4096, this, 1, &task_) != pdPASS)
            return false;
        if (!state_.target(p))
            return false;
        xTaskNotifyGive(task_);
        return true;
    }
    void lookAway() override {
        std::lock_guard lock(mutex_);
        state_.away();
        if (task_)
            xTaskNotifyGive(task_);
    }
    bool setTorque(bool on) override {
        std::lock_guard lock(mutex_);
        return state_.torque(on);
    }
    void reset() override {
        std::lock_guard lock(mutex_);
        state_.reset();
        if (task_)
            xTaskNotifyGive(task_);
    }
    bool beginTemporary() override {
        std::lock_guard lock(mutex_);
        return state_.beginTemporary();
    }
    bool temporaryPose(robot_io::Rotation pose, double seconds) override {
        std::lock_guard lock(mutex_);
        return state_.temporaryPose(pose, seconds);
    }
    bool endTemporary() override {
        std::lock_guard lock(mutex_);
        return state_.endTemporary();
    }
    void supersedeTemporary() override {
        std::lock_guard lock(mutex_);
        state_.supersedeTemporary();
    }
};
} // namespace
Gaze &gazeController(ExpressionState &face, robot_io::Motion *motor) {
    static Controller controller(face, motor);
    return controller;
}
} // namespace stackchan::motion
