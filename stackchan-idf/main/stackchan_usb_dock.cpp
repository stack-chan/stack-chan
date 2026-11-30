#include "stackchan_usb_dock.hpp"
#include "stackchan_approval_view.hpp"
#include "../../host/runtime/remote_conversation.hpp"
#include "../sdk/include/stackchan/remote_session_abi.h"
#include "stackchan/usb_audio_wire.hpp"
#include "stackchan_usb_caption.hpp"
#include "../../core/conversation/usb_mouth.hpp"
#include "stackchan/voice.hpp"
#include <driver/usb_serial_jtag.h>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_random.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#if CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG
#include <hal/usb_serial_jtag_ll.h>
#endif
#include <algorithm>
#include <atomic>
#include <mutex>
#include <new>
#include <unistd.h>

namespace stackchan::usb {
namespace {
bool ok(voice::Status status) { return !std::holds_alternative<voice::Failure>(status); }
std::mutex captionLock;
expression::BalloonModel* captionSource{};
uint64_t captionGeneration{};
std::atomic<bool> captionActive{};
class BoardAudio final : public Audio, public CaptionPort {
    voice::AudioRuntime &runtime_;
    expression::BalloonModel captionBalloon_;
    conversation::UsbPlaybackMouth mouth_;
    bool enabled_ = true;

  public:
    explicit BoardAudio(voice::AudioRuntime &runtime) : runtime_(runtime) {}
    bool begin(bool mic) override {
        if (!enabled_ || !ok(runtime_.acquire({300, 12288})))
            return false;
        if (!ok(runtime_.setInputEnabled(mic))) {
            runtime_.abortPlayback();
            return false;
        }
        if (!mic)
            mouth_.start(uint32_t(esp_timer_get_time() / 1000));
        return true;
    }
    bool read(int16_t *samples, unsigned n) override { return ok(runtime_.read({16000, 1}, samples, n)); }
    bool write(const int16_t *samples, unsigned n, unsigned rate) override {
        if (!ok(runtime_.write({rate, 1}, samples, n)))
            return false;
        mouth_.samples(samples, n);
        return true;
    }
    bool finish(bool abort) override {
        mouth_.stop();
        return ok(abort ? runtime_.abortPlayback() : runtime_.release());
    }
    int mouthStep() { return mouth_.step(uint32_t(esp_timer_get_time() / 1000)); }
    void disable() { enabled_ = false; }
    void showCaption(const std::string& text) override {
        std::lock_guard lock(captionLock);
        if (!showCaptionBalloon(captionBalloon_, text))
            return;
        captionSource = &captionBalloon_;
        ++captionGeneration;
        captionActive.store(true);
    }
    void clearCaption() override {
        std::lock_guard lock(captionLock);
        captionActive.store(false);
        captionSource = nullptr;
        ++captionGeneration;
    }
};
struct Active {
    Active(voice::AudioRuntime& runtime, bool remote, expression::DrawerModel* drawer)
        : audio(runtime), control(esp_random()), dock(audio, remote ? &control : nullptr, &audio),
          remoteEnabled(remote), approval(drawer) {}
    BoardAudio audio;
    RemoteControl control;
    Dock dock;
    bool remoteEnabled;
    ApprovalView approval;
    uint32_t retiring{};
    bool installed{}, connected{};
    vprintf_like_t previousLog{};
    int64_t stalledSince{};
};
Active *active;
std::atomic<bool> runningTask{};
std::atomic<MediaStatus> displayedStatus{MediaStatus::idle};
std::atomic<int> displayedMouth{-1};
std::atomic<uint32_t> approvalSession{}, approvalWidgets{}, presentedSession{};
uint32_t retirementGeneration{};
std::mutex consoleLock;
int quiet(const char *, va_list) { return 0; }
} // namespace
int readTouchConsole(char *data, unsigned size) {
    std::lock_guard lock(consoleLock);
    if (active)
        return 0;
#if CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG
    if (usb_serial_jtag_is_driver_installed())
        return usb_serial_jtag_read_bytes(data, size, 0);
    // Let the dock install its interrupt driver only when it owns the port.
    return usb_serial_jtag_ll_read_rxfifo(reinterpret_cast<uint8_t*>(data), size);
#else
    return ::read(STDIN_FILENO, data, size);
#endif
}
static void destroyDock() {
    runningTask.store(false);
    displayedStatus.store(MediaStatus::idle);
    displayedMouth.store(-1);
    approvalSession.store(0);
    active->approval.close();
    active->dock.reset();
    if (active->installed) {
        usb_serial_jtag_wait_tx_done(pdMS_TO_TICKS(100));
        usb_serial_jtag_driver_uninstall();
    }
    esp_log_set_vprintf(active->previousLog);
    active->~Active();
    heap_caps_free(active);
    active = nullptr;
}
static int32_t start(voice::AudioRuntime& audio, bool remote, expression::DrawerModel* drawer = nullptr) {
    std::lock_guard lock(consoleLock);
    if (active && active->retiring)
        destroyDock();
    if (active)
        return SC_BUSY;
    void *storage = heap_caps_malloc(sizeof(Active), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!storage)
        return SC_LIMIT;
    auto* state = new (storage) Active(audio, remote, drawer);
    state->installed = !usb_serial_jtag_is_driver_installed();
    if (state->installed) {
        usb_serial_jtag_driver_config_t cfg{};
        cfg.tx_buffer_size = 2048;
        cfg.rx_buffer_size = 8192;
        if (usb_serial_jtag_driver_install(&cfg) != ESP_OK) {
            state->~Active();
            heap_caps_free(state);
            return SC_IO;
        }
    }
    state->previousLog = esp_log_set_vprintf(quiet);
    active = state;
    return SC_OK;
}
int32_t startDock(voice::AudioRuntime& audio) {
    return start(audio, false);
}
int32_t remoteCall(voice::AudioRuntime& audio, expression::DrawerModel* drawer, uint32_t op, uint8_t* data, uint32_t size) {
    if (op == SC_REMOTE_ACTIVATE)
        return size ? SC_INVALID : start(audio, true, drawer);
    std::lock_guard lock(consoleLock);
    if (!active || active->retiring || !active->remoteEnabled)
        return SC_UNAVAILABLE;
    if (size != sizeof(sc_remote_status))
        return SC_INVALID;
    auto& control = active->control;
    if (op == SC_REMOTE_START || op == SC_REMOTE_STOP)
        control.request(op == SC_REMOTE_START ? conversation::Operation::start
                                              : conversation::Operation::stop,
                        esp_timer_get_time() / 1000);
    sc_remote_status view{};
    view.state = static_cast<uint32_t>(control.session().state());
    view.transport = static_cast<uint32_t>(control.session().transport());
    if (control.session().lastRequest())
        control.requestId(view.request_id);
    std::snprintf(view.error, sizeof(view.error), "%s", control.session().error().c_str());
    std::memcpy(data, &view, sizeof(view));
    return SC_OK;
}
static int32_t poll() {
    auto *s = active;
    if (!s)
        return SC_UNAVAILABLE;
    if (s->remoteEnabled)
        s->control.pump(s->dock, esp_timer_get_time() / 1000);
    if (!usb_serial_jtag_is_connected()) {
        if (s->connected)
            s->dock.reset();
        s->connected = false;
        s->stalledSince = 0;
        return SC_OK;
    }
    s->connected = true;
    for (unsigned i = 0; i < 6; ++i) {
        if (s->dock.pending()) {
            int n = usb_serial_jtag_write_bytes(s->dock.output(), s->dock.pending(), 0);
            if (n < 0)
                return SC_IO;
            if (!n) {
                auto now = esp_timer_get_time();
                if (!s->stalledSince)
                    s->stalledSince = now;
                if (now - s->stalledSince >= 1500000) {
                    s->dock.reset();
                    s->stalledSince = 0;
                }
                break;
            }
            s->stalledSince = 0;
            s->dock.consume(unsigned(n));
            continue;
        }
        uint8_t input[512];
        unsigned capacity = std::min<unsigned>(sizeof(input), s->dock.space());
        int n = capacity ? usb_serial_jtag_read_bytes(input, capacity, 0) : 0;
        if (n < 0)
            return SC_IO;
        if (n)
            s->dock.accept(input, unsigned(n));
        s->dock.pump(n == 0);
        if (!n && !s->dock.pending())
            break;
    }
    return SC_OK;
}
int32_t pollDock() {
    std::lock_guard lock(consoleLock);
    if (!active || active->retiring)
        return SC_UNAVAILABLE;
    auto result = poll();
    auto& view = active->approval;
    auto& queue = active->control.approvals();
    view.update(queue);
    if (view.session() != approvalSession.load()) {
        presentedSession.store(0);
        approvalWidgets.store(view.widgets());
        approvalSession.store(view.session());
    }
    if (view.session() && presentedSession.load() == view.session())
        queue.displayed(view.revision());
    runningTask.store(active->control.taskRunning());
    displayedStatus.store(active->dock.displayStatus());
    displayedMouth.store(active->audio.mouthStep());
    return result;
}
bool isApprovalFrame(uint32_t session, uint32_t revision) {
    return session && approvalSession.load() == session && approvalWidgets.load() == revision;
}
void approvalFrame(uint32_t session, uint32_t revision) {
    if (isApprovalFrame(session, revision))
        presentedSession.store(session);
}
bool approvalTap(uint32_t session, uint32_t event) {
    if (!session || approvalSession.load() != session)
        return false;
    std::lock_guard lock(consoleLock);
    return active && active->approval.tap(active->control.approvals(), session, event);
}
bool taskRunning() { return runningTask.load(); }
MediaStatus displayStatus() { return displayedStatus.load(); }
int playbackMouthStep() { return displayedMouth.load(); }
bool captionVisible() { return captionActive.load(); }
void snapshotCaption(uint64_t& revision, expression::BalloonLayout& layout) {
    std::lock_guard lock(captionLock);
    if (revision == captionGeneration)
        return;
    revision = captionGeneration;
    if (captionSource) {
        uint64_t force = UINT64_MAX;
        captionSource->snapshot(force, layout);
    } else {
        layout.width = 0;
    }
}
static void finishStop(void*) {
    uint32_t generation{};
    xTaskNotifyWait(0, UINT32_MAX, &generation, portMAX_DELAY);
    for (;;) {
        {
            std::lock_guard lock(consoleLock);
            if (!active || active->retiring != generation)
                break;
            if (poll() != SC_OK || !active->control.session().pending()) {
                destroyDock();
                break;
            }
        }
        vTaskDelay(pdMS_TO_TICKS(10) ? pdMS_TO_TICKS(10) : 1);
    }
    vTaskDelete(nullptr);
}
void closeDock(bool finishRequest) {
    std::lock_guard lock(consoleLock);
    if (!active || active->retiring)
        return;
    runningTask.store(false);
    displayedStatus.store(MediaStatus::idle);
    displayedMouth.store(-1);
    active->control.closeApprovals();
    approvalSession.store(0);
    active->approval.close();
    if (finishRequest && active->remoteEnabled && active->control.session().lastRequest()) {
        active->audio.disable();
        active->dock.abortAudio();
        active->control.request(conversation::Operation::stop, esp_timer_get_time() / 1000);
        if (!++retirementGeneration)
            ++retirementGeneration;
        active->retiring = retirementGeneration;
        TaskHandle_t worker{};
        if (active->control.session().pending() &&
            xTaskCreate(finishStop, "dock-stop", 6144, nullptr, 3, &worker) == pdPASS) {
            xTaskNotify(worker, retirementGeneration, eSetValueWithOverwrite);
            return;
        }
        poll();
    }
    destroyDock();
}
} // namespace stackchan::usb
