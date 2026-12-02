#include "stackchan_sd_card.hpp"
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <sys/stat.h>
#ifdef ESP_PLATFORM
#include "M5Unified.h"
#include "driver/gpio.h"
#include "driver/sdspi_host.h"
#include "esp_rom_gpio.h"
#include "esp_vfs_fat.h"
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
class Bus {
    std::lock_guard<std::mutex> guard_{board::peripheralBus()};

  public:
    Bus() {
        M5.Display.waitDMA();
        esp_rom_gpio_connect_in_signal(GPIO_NUM_35, FSPIQ_IN_IDX, false);
        gpio_set_direction(GPIO_NUM_35, GPIO_MODE_INPUT);
    }
    ~Bus() { gpio_set_direction(GPIO_NUM_35, GPIO_MODE_OUTPUT); }
};
class Card {
    std::lock_guard<std::mutex> guard_{cardMutex};
    sdmmc_card_t* card_{};

  public:
    bool open() {
        const auto board = M5.getBoard();
        if (board != m5::board_t::board_M5StackCoreS3 && board != m5::board_t::board_M5StackCoreS3SE &&
            board != m5::board_t::board_M5StackChan)
            return false;
        Bus bus;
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
struct Bus {};
struct Card {
    bool open() const { return true; }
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

Result read(const char* name, uint8_t* output, size_t capacity, size_t& used) {
    used = 0;
    if (!filename(name) || !output || !capacity)
        return Result::invalid;
    Card card;
    if (!card.open())
        return Result::unavailable;
    const FilePath path(name);
    FILE* file;
    size_t length;
    {
        [[maybe_unused]] Bus bus;
        struct stat info{};
        if (stat(path.text, &info) != 0)
            return filesystemError();
        if (!S_ISREG(info.st_mode) || info.st_size <= 0)
            return Result::invalid;
        if (uint64_t(info.st_size) > capacity)
            return Result::tooLarge;
        length = size_t(info.st_size);
        file = std::fopen(path.text, "rb");
        if (!file)
            return filesystemError();
    }
    size_t offset = 0;
    while (offset < length) {
        [[maybe_unused]] Bus bus;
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
} // namespace stackchan::sd_card
