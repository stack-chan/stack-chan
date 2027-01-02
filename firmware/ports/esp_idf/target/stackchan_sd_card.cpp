#include "stackchan_sd_card.hpp"
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <sys/stat.h>
#ifdef ESP_PLATFORM
#include "driver/gpio.h"
#include "driver/sdspi_host.h"
#include "esp_rom_gpio.h"
#include "esp_vfs_fat.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "soc/gpio_sig_map.h"
#include "stackchan/board_bus.hpp"
#include <mutex>
#endif

namespace stackchan::sd_card {
namespace {
#ifdef ESP_PLATFORM
constexpr char mountPoint[] = "/sdcard";
constexpr char directory[] = "/sdcard/mods";
std::mutex cardMutex;
bool lock(std::unique_lock<std::mutex>& guard, CancelCheck cancel, void* context) {
    if (!cancel) { guard.lock(); return true; }
    const auto start = esp_timer_get_time();
    while (!cancel(context) && esp_timer_get_time() - start < 2000000) {
        if (guard.try_lock()) return true;
        vTaskDelay(1);
    }
    return false;
}
class Bus {
    std::unique_lock<std::mutex> guard_{board::spiBus(), std::defer_lock};

  public:
    Bus(CancelCheck cancel = nullptr, void* context = nullptr) {
        if (!lock(guard_, cancel, context)) return;
        esp_rom_gpio_connect_in_signal(GPIO_NUM_35, FSPIQ_IN_IDX, false);
        gpio_set_direction(GPIO_NUM_35, GPIO_MODE_INPUT);
    }
    explicit operator bool() const { return guard_.owns_lock(); }
    ~Bus() { if (guard_.owns_lock()) gpio_set_direction(GPIO_NUM_35, GPIO_MODE_OUTPUT); }
};
class Card {
    std::unique_lock<std::mutex> guard_{cardMutex, std::defer_lock};
    sdmmc_card_t* card_{};

  public:
    Card(CancelCheck cancel = nullptr, void* context = nullptr) { lock(guard_, cancel, context); }
    bool open(CancelCheck cancel = nullptr, void* context = nullptr) {
        if (!guard_.owns_lock()) return false;
        Bus bus(cancel, context);
        if (!bus) return false;
        sdmmc_host_t host = SDSPI_HOST_DEFAULT();
        host.slot = SPI2_HOST;
        sdspi_device_config_t device = SDSPI_DEVICE_CONFIG_DEFAULT();
        device.host_id = SPI2_HOST;
        device.gpio_cs = GPIO_NUM_4;
        esp_vfs_fat_mount_config_t config{};
        config.max_files = 1;
        return esp_vfs_fat_sdspi_mount(mountPoint, &host, &device, &config, &card_) == ESP_OK;
    }
    ~Card() {
        if (card_) {
            Bus bus;
            esp_vfs_fat_sdcard_unmount(mountPoint, card_);
        }
    }
};
#else
constexpr char directory[] = "mods";
struct Bus {
    Bus(CancelCheck = nullptr, void* = nullptr) {}
    explicit operator bool() const { return true; }
};
struct Card {
    Card(CancelCheck = nullptr, void* = nullptr) {}
    bool open(CancelCheck = nullptr, void* = nullptr) const { return true; }
};
#endif
bool filename(const char* name) {
    if (!name)
        return false;
    auto n = strnlen(name, 71);
    if (n < 7 || n > 70 || std::strcmp(name + n - 6, ".scmod") != 0)
        return false;
    for (size_t i = 0; i < n - 6; ++i) {
        char c = name[i];
        if (!(c >= 'a' && c <= 'z') && !(c >= 'A' && c <= 'Z') && !(c >= '0' && c <= '9') && c != '-' &&
            c != '_')
            return false;
    }
    return true;
}
struct FilePath {
    char text[sizeof(directory) + 1 + 70]{};
    explicit FilePath(const char* name) { std::snprintf(text, sizeof(text), "%s/%s", directory, name); }
};
Result filesystemError() {
    return errno == ENOENT ? Result::missing : Result::io;
}
} // namespace

Result list(void* context, Entry entry) {
    if (!entry)
        return Result::invalid;
    Card card;
    if (!card.open())
        return Result::unavailable;
    DIR* files;
    {
        [[maybe_unused]] Bus bus;
        files = opendir(directory);
    }
    if (!files)
        return filesystemError();
    Result result = Result::ok;
    for (;;) {
        dirent* item;
        {
            [[maybe_unused]] Bus bus;
            errno = 0;
            item = readdir(files);
            if (!item) {
                if (errno)
                    result = Result::io;
                break;
            }
        }
        if (!filename(item->d_name) || item->d_type != DT_REG)
            continue;
        if (!entry(context, item->d_name))
            break;
    }
    [[maybe_unused]] Bus bus;
    return closedir(files) == 0 ? result : Result::io;
}

static Result readMounted(const char* path, uint8_t* output, size_t capacity, size_t& used,
                       CancelCheck cancel, void* context, bool exact) {
    used = 0;
    if (!output || !capacity) return Result::invalid;
    if (cancel && cancel(context)) return Result::unavailable;
    FILE* file;
    size_t length;
    {
        Bus bus(cancel, context);
        if (!bus || (cancel && cancel(context))) return Result::unavailable;
        struct stat info{};
        if (stat(path, &info) != 0)
            return filesystemError();
        if (!S_ISREG(info.st_mode) || info.st_size <= 0)
            return Result::invalid;
        if (uint64_t(info.st_size) > capacity)
            return Result::tooLarge;
        length = size_t(info.st_size);
        if (exact && length != capacity) return Result::invalid;
        file = std::fopen(path, "rb");
        if (!file)
            return filesystemError();
    }
    size_t offset = 0;
    while (offset < length) {
        if (cancel && cancel(context)) break;
        Bus bus(cancel, context);
        if (!bus) break;
        const size_t count = length - offset > 4096 ? 4096 : length - offset;
        if (std::fread(output + offset, 1, count, file) != count)
            break;
        offset += count;
    }
    [[maybe_unused]] Bus bus;
    bool complete = offset == length && std::fgetc(file) == EOF && !std::ferror(file);
    if (std::fclose(file) || !complete)
        return Result::io;
    used = offset;
    return Result::ok;
}
Result read(const char* name, uint8_t* output, size_t capacity, size_t& used) {
    used = 0;
    if (!filename(name) || !output || !capacity) return Result::invalid;
    const FilePath path(name);
    Card card;
    if (!card.open()) return Result::unavailable;
    return readMounted(path.text, output, capacity, used, nullptr, nullptr, false);
}
#ifdef STACKCHAN_HAS_LOCAL_TTS
Result readModels(const local_tts_pack::ModelId (&ids)[3], uint8_t* const (&outputs)[3],
                  const size_t (&sizes)[3], CancelCheck cancel, void* context) {
    using namespace local_tts_pack;
    const Model* selected[3]{};
    for (unsigned i = 0; i < 3; ++i) {
        for (const auto& model : models) if (model.id == ids[i]) selected[i] = &model;
        if (!selected[i] || !outputs[i] || sizes[i] != selected[i]->bytes) return Result::invalid;
    }
    if (cancel && cancel(context)) return Result::unavailable;
    Card card(cancel, context);
    if (!card.open(cancel, context)) return Result::unavailable;
    for (unsigned i = 0; i < 3; ++i) {
        char path[128]{};
#ifdef ESP_PLATFORM
        constexpr char prefix[] = "/sdcard/";
#else
        constexpr char prefix[] = "";
#endif
        const int length = std::snprintf(path, sizeof(path), "%s%s/%s", prefix, local_tts_pack::directory, selected[i]->filename);
        if (length < 0 || size_t(length) >= sizeof(path)) return Result::invalid;
        size_t used = 0;
        auto result = readMounted(path, outputs[i], sizes[i], used, cancel, context, true);
        if (result != Result::ok || used != sizes[i]) return result == Result::ok ? Result::io : result;
    }
    return Result::ok;
}
#endif
} // namespace stackchan::sd_card
