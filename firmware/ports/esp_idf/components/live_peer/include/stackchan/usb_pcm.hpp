#pragma once
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_rom_crc.h>

bool testNetwork(const char*, const char*);
namespace stackchan::live::fixture {
// One immutable clip per boot. Once armed, missing data always means silence.
inline std::atomic<bool> armed{}, playing{};
inline uint8_t* pcm{};
inline size_t length{}, written{}, cursor{};
inline bool sealed{};
inline std::atomic<int> opusCore{1};
inline void command(char* line) {
    if (!strncmp(line, "join ", 5)) {
        char* pass = strchr(line + 5, ' ');
        if (pass)
            *pass++ = 0;
        bool ok = pass && testNetwork(line + 5, pass);
        ESP_LOGI("netcheck", "temporary=%u", unsigned(ok));
        return;
    }
    if (!strcmp(line, "opus0") || !strcmp(line, "opus1")) {
        opusCore = line[4] - '0';
        ESP_LOGI("opus-time", "next=%d", opusCore.load());
        return;
    }
    unsigned size, crc;
    char extra;
    if (!sealed && sscanf(line, "begin %u%c", &size, &extra) == 1 && size && size <= 320000 && !(size % 2)) {
        armed = true;
        if (!pcm)
            pcm = static_cast<uint8_t*>(heap_caps_malloc(320000, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        if (pcm) {
            length = size;
            written = 0;
            ESP_LOGI("usbpcm", "armed=%u", size);
            return;
        }
    } else if (*line == '+' && !sealed && pcm) {
        const size_t n = strlen(++line);
        if (n && !(n % 2) && n / 2 <= length - written) {
            for (size_t i = 0; i < n; i++) {
                const char c = line[i];
                if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')))
                    return;
                unsigned digit = c <= '9' ? c - '0' : c - 'a' + 10;
                auto& byte = pcm[written + i / 2];
                byte = i % 2 ? byte | digit : digit << 4;
            }
            written += n / 2;
            ESP_LOGI("usbpcm", "bytes=%u", unsigned(written));
            return;
        }
    } else if (pcm && written == length && !sealed && sscanf(line, "seal %x%c", &crc, &extra) == 1 &&
               esp_rom_crc32_le(0, pcm, length) == crc) {
        sealed = true;
        ESP_LOGI("usbpcm", "verified=%u", unsigned(length));
        return;
    } else if (sealed && !strcmp(line, "play") && !playing.load()) {
        cursor = 0;
        playing = true;
        ESP_LOGI("usbpcm", "playing=1");
        return;
    }
    ESP_LOGW("usbpcm", "rejected");
}
inline bool feed(char c) {
    static char line[1030];
    static int n = -1;
    if (n < 0) {
        if (c != '!')
            return false;
        n = 0;
    } else if (c == '\n') {
        if (n < int(sizeof(line))) {
            line[n] = 0;
            command(line);
        }
        volatile char* secret = line;
        for (int i = 0; i < n; ++i)
            secret[i] = 0;
        n = -1;
    } else if (c != '\r' && n < int(sizeof(line)))
        line[n++] = c;
    return true;
}
inline void replace(int16_t* data, size_t samples, bool gate) {
    if (!armed.load())
        return;
    memset(data, 0, samples * 2);
    if (gate || !playing.load())
        return;
    const size_t n = std::min(samples * 2, length - cursor);
    memcpy(data, pcm + cursor, n);
    cursor += n;
    if (cursor == length)
        playing = false;
}
} // namespace stackchan::live::fixture
