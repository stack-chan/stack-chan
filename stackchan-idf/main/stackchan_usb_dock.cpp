#include "stackchan_usb_dock.hpp"
#include "stackchan/usb_audio_wire.hpp"
#include "stackchan/voice.hpp"
#include <driver/usb_serial_jtag.h>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_timer.h>
#if CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG
#include <hal/usb_serial_jtag_ll.h>
#endif
#include <algorithm>
#include <mutex>
#include <new>
#include <unistd.h>

namespace stackchan::usb {
namespace {
bool ok(voice::Status status) { return !std::holds_alternative<voice::Failure>(status); }
class BoardAudio final : public Audio {
    voice::AudioRuntime &runtime_;

  public:
    explicit BoardAudio(voice::AudioRuntime &runtime) : runtime_(runtime) {}
    bool begin(bool mic) override {
        if (!ok(runtime_.acquire({300, 12288})))
            return false;
        if (!ok(runtime_.setInputEnabled(mic))) {
            runtime_.abortPlayback();
            return false;
        }
        return true;
    }
    bool read(int16_t *samples, unsigned n) override { return ok(runtime_.read({16000, 1}, samples, n)); }
    bool write(const int16_t *samples, unsigned n, unsigned rate) override {
        return ok(runtime_.write({rate, 1}, samples, n));
    }
    bool finish(bool abort) override { return ok(abort ? runtime_.abortPlayback() : runtime_.release()); }
};
struct Active {
    explicit Active(voice::AudioRuntime &runtime) : audio(runtime), dock(audio) {}
    BoardAudio audio;
    Dock dock;
    bool installed{}, connected{};
    vprintf_like_t previousLog{};
    int64_t stalledSince{};
};
Active *active;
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
    return usb_serial_jtag_ll_read_rxfifo(reinterpret_cast<uint8_t *>(data), size);
#else
    return ::read(STDIN_FILENO, data, size);
#endif
}
int32_t startDock(voice::AudioRuntime &audio) {
    std::lock_guard lock(consoleLock);
    if (active)
        return SC_BUSY;
    void *storage = heap_caps_malloc(sizeof(Active), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!storage)
        return SC_LIMIT;
    auto *state = new (storage) Active(audio);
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
int32_t pollDock() {
    auto *s = active;
    if (!s)
        return SC_UNAVAILABLE;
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
void closeDock() {
    std::lock_guard lock(consoleLock);
    if (!active)
        return;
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
} // namespace stackchan::usb
