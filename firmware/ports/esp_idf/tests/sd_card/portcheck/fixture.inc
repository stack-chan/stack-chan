#include <atomic>
#include <fcntl.h>
#include <unistd.h>
#ifdef ESP_PLATFORM
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#endif
#include "payload.inc"

namespace stackchan::sd_card::trial {
namespace {
#ifdef ESP_PLATFORM
constexpr char name[] = "/sdcard/mods/PortCheck20261201.scmod";
#else
constexpr char name[] = "mods/PortCheck20261201.scmod";
#endif
#if STACKCHAN_SD_SEED
constexpr char mode[] = "seed";
#else
constexpr char mode[] = "cleanup";
#endif
std::atomic<const char*> state{"ready"};
void report() {
    ESP_LOGI("sd-trial", "mode=%s status=%s", mode, state.load());
}

class File {
    int descriptor;

  public:
    int error{};
    explicit File(int flags) {
        Bus bus;
        descriptor = ::open(name, flags, 0600);
        if (descriptor < 0)
            error = errno;
    }
    ~File() { close(); }
    bool valid() const { return descriptor >= 0; }
    bool close() {
        if (!valid())
            return true;
        Bus bus;
        int result = ::close(descriptor);
        descriptor = -1;
        return result == 0;
    }
    template <class F> bool chunks(F action) {
        using std::size_t;
        for (size_t done = 0; done < sizeof(payload);) {
            size_t count = std::min<size_t>(sizeof(payload) - done, 512);
            Bus bus;
            const ssize_t n = action(descriptor, done, count);
            if (n <= 0 || static_cast<size_t>(n) > count)
                return false;
            done += n;
        }
        return true;
    }
    bool same() {
        uint8_t buf[512];
        if (!chunks([&](int fd, size_t offset, size_t count) -> ssize_t {
                ssize_t n = ::read(fd, buf, count);
                return n > 0 && !std::memcmp(buf, payload + offset, static_cast<size_t>(n)) ? n : -1;
            }))
            return false;
        Bus bus;
        return ::read(descriptor, buf, 1) == 0;
    }
    bool write() {
        if (!chunks([](int fd, size_t offset, size_t count) { return ::write(fd, payload + offset, count); }))
            return false;
        Bus bus;
        return ::fsync(descriptor) == 0;
    }
};
const char* operate() {
    Card card;
    if (!card.open())
        return "unavailable";
    {
        Bus bus;
        struct stat info{};
        if (::stat(directory, &info) || !S_ISDIR(info.st_mode))
            return "missing-directory";
    }
#if STACKCHAN_SD_SEED
    {
        File output(O_CREAT | O_EXCL | O_WRONLY);
        if (!output.valid())
            return output.error == EEXIST ? "collision" : "create-error";
        if (!output.write() || !output.close())
            return "write-error";
    }
#endif
    File input(O_RDONLY);
    if (!input.valid())
        return "open-error";
    if (!input.same() || !input.close())
        return "mismatch";
#if STACKCHAN_SD_SEED
    return "created";
#else
    Bus bus;
    if (::unlink(name))
        return "unlink-error";
    struct stat info{};
    if (::stat(name, &info) == 0 || errno != ENOENT)
        return "still-present";
    return "removed";
#endif
}
void run(void*) {
    state.store(operate());
    report();
    vTaskDelete(nullptr);
}
} // namespace
void command(const char* line, bool ready) {
    if (!std::strcmp(line, "sdtrial status")) {
        report();
        return;
    }
    if (std::strcmp(line, "sdtrial " STACKCHAN_SD_COMMAND " PortCheck20261201.scmod"))
        return;
    if (!ready) {
        ESP_LOGI("sd-trial", "mode=%s status=not-ready", mode);
        return;
    }
    static bool started;
    if (!started) {
        started = true;
        state.store("working");
        if (xTaskCreate(run, "sd-trial", 6144, nullptr, 3, nullptr) != pdPASS)
            state.store("task-error");
    }
    report();
}
} // namespace stackchan::sd_card::trial
