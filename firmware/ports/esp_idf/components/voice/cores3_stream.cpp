// CoreS3 codec setup adapted from M5Unified 8108bfad, src/M5Unified.cpp.
// Copyright (c) 2021 M5Stack. See LICENSE-M5Stack for the MIT license.
#include "cores3_stream.hpp"
#include "capture_sequence.hpp"
#include "playback_pcm.hpp"
#include "stackchan/board_bus.hpp"
#include <LovyanHAL.hpp>
#include <algorithm>
#include <board/i2c.hpp>
#include <esp_log.h>
#include <esp_timer.h>
#include <mutex>

namespace stackchan::voice {
namespace {
constexpr uint8_t aw9523 = 0x58, aw88298 = 0x36, es7210 = 0x40;
constexpr size_t frameBytes = 2 * sizeof(int16_t);
constexpr uint32_t timeoutMs = 200;

bool speakerPower(bool enabled) {
    // AW9523 P02 shares its output register with other board peripherals.
    std::lock_guard lock(board::i2cBus());
    uint8_t pins{};
    return board::readRegister(aw9523, 0x02, &pins, 1) &&
           board::writeRegister8(aw9523, 0x02, enabled ? pins | 4 : pins & ~4);
}

bool amplifier(uint8_t reg, uint16_t value) {
    const uint8_t bytes[]{uint8_t(value >> 8), uint8_t(value)};
    std::lock_guard lock(board::i2cBus());
    return board::writeRegister(aw88298, reg, bytes, sizeof(bytes));
}

bool startSpeaker(uint32_t rate, uint8_t attenuation) {
    // AW88298 I2SCTRL, 16-bit stereo. Live uses 16 kHz, mixed PCM uses 48 kHz.
    const uint16_t clock = rate == 16000 ? 0x14c3 : 0x14c8;
    if (!speakerPower(true) || !amplifier(0x61, 0x0673) || !amplifier(0x05, 0x0018) ||
        !amplifier(0x04, 0x4040) || !amplifier(0x06, clock) ||
        !amplifier(0x0c, uint16_t(attenuation << 8) | 0x64))
        return false;
    uint8_t actual[2]{};
    {
        std::lock_guard lock(board::i2cBus());
        if (!board::readRegister(aw88298, 0x0c, actual, sizeof(actual)))
            return false;
    }
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
    if (rate == 16000)
        ESP_LOGI("live-amp", "AW88298 0x0c=%02x%02x", actual[0], actual[1]);
#endif
    return actual[0] == attenuation && actual[1] == 0x64;
}

bool microphone(uint8_t reg, uint8_t value) {
    std::lock_guard lock(board::i2cBus());
    return board::writeRegister8(es7210, reg, value);
}

bool startMicrophone() {
    constexpr uint8_t setup[][2] = {
        {0x00, 0xff}, {0x00, 0x41}, {0x01, 0x1f}, {0x06, 0x00}, {0x07, 0x20}, {0x08, 0x10}, {0x09, 0x30},
        {0x0a, 0x30},                                           // ADC startup
        {0x20, 0x0a}, {0x21, 0x2a}, {0x22, 0x0a}, {0x23, 0x2a}, // high-pass filters
        {0x02, 0xc1}, {0x04, 0x01}, {0x05, 0x00}, {0x11, 0x60}, // MCLK = 256 fs, 16-bit I2S
        {0x40, 0x42}, {0x41, 0x70}, {0x42, 0x70},               // bias
        {0x43, 0x1b}, {0x44, 0x1b}, {0x45, 0x00}, {0x46, 0x00}, // MIC1/2 gain, MIC3/4 off
        {0x47, 0x00}, {0x48, 0x00}, {0x49, 0x00}, {0x4a, 0x00}, {0x4b, 0x00}, {0x4c, 0xff}, {0x01, 0x14},
    };
    for (const auto& pair : setup)
        if (!microphone(pair[0], pair[1]))
            return false;
    return true;
}

Failure ioFailure(lhal::v2::error::error_t error) {
    return error == lhal::v2::error::error_t::TIMEOUT_ERROR ? Failure::deadline_exceeded
                                                            : Failure::provider_failed;
}

template <class Transfer> Status transfer(size_t bytes, size_t& done, Transfer operation) {
    const auto deadline = esp_timer_get_time() + timeoutMs * 1000;
    while (done < bytes) {
        const auto remainingUs = deadline - esp_timer_get_time();
        if (remainingUs <= 0)
            return Failure::deadline_exceeded;
        // IDF applies its timeout to each DMA descriptor independently.
        const auto request = std::min(bytes - done, CaptureSequence::blockFrames * frameBytes);
        const auto wait = lhal::v2::bus::WaitFor::ms((remainingUs + 999) / 1000);
        const auto count = operation(done, request, wait);
        if (!count.has_value())
            return ioFailure(count.error());
        if (!*count)
            return Failure::deadline_exceeded;
        if (*count > request)
            return Failure::provider_failed;
        done += *count;
    }
    return esp_timer_get_time() <= deadline ? success() : Status(Failure::deadline_exceeded);
}
} // namespace

bool CoreS3Stream::open(Mode mode, uint32_t rate, uint8_t attenuation) {
    if (input_ || output_ || (mode == Mode::playback && rate != PlaybackPcm::rate) ||
        (mode == Mode::duplex && rate != 16000) || (mode == Mode::capture && rate != 16000 && rate != 48000))
        return false;
    const bool input = mode != Mode::playback;
    const bool output = mode != Mode::capture;
    // Use whole 120-frame DMA descriptors. Duplex keeps a 30 ms ring in each direction.
    const auto txFrames = input ? DuplexSession::dmaFrames : playbackDmaFrames;
    const auto rxFrames = output ? DuplexSession::dmaFrames : CaptureSequence::dmaFrames(rate);
    const auto pins = lhal::v2::i2s::BusConfig{}
                          .setPinMclk(0)
                          .setPinBclk(34)
                          .setPinWs(33)
                          .setPinDout(output ? 13 : -1)
                          .setPinDin(input ? 14 : -1)
                          .setTxBufferSize(txFrames * frameBytes)
                          .setRxBufferSize(rxFrames * frameBytes);
    auto bus = lhal::v2::DefaultHal.I2S.acquire(pins);
    if (!bus.has_value())
        return false;
    bus_ = *bus;
    const auto wait = lhal::v2::bus::WaitFor::ms(timeoutMs);
    // IDF applies the timeout per DMA descriptor. A 160-frame duplex block
    // can span three 120-frame descriptors when it begins mid-buffer.
    const auto ioWait = mode == Mode::duplex ? lhal::v2::bus::WaitFor::ms(timeoutMs / 3) : wait;
    config_.setSampleRateHz(rate)
        .setChannels(2)
        .setBitsPerSample(16)
        .setLockWait(wait)
        .setWriteTimeout(ioWait)
        .setReadTimeout(ioWait);
    // LovyanHAL allocates the wired channels on the first access. Do it here so
    // setup failures release all resources before returning the lease.
    auto startClocks = [&]() {
        lhal::v2::i2s::Accessor io(bus_, config_);
        if (output)
            return io.tx().beginAccess().has_value() && io.tx().endAccess().has_value();
        return io.rx().beginAccess().has_value() && io.rx().endAccess().has_value();
    };
    output_ = output;
    input_ = input;
    if ((output && !startSpeaker(rate, attenuation)) || (input && !startMicrophone()) || !startClocks() ||
        (mode == Mode::playback && !mute(false))) {
        close();
        return false;
    }
    return true;
}

bool CoreS3Stream::mute(bool muted) {
    // SYSCTRL2.HMUTE leaves the ADC and the shared I2S clocks running.
    return output_ && amplifier(0x05, muted ? 0x0018 : 0x0008);
}

Outcome<size_t> CoreS3Stream::readableFrames() {
    lhal::v2::i2s::RxAccessor rx(bus_, config_);
    const auto bytes = rx.readableBytes();
    if (!bytes.has_value())
        return ioFailure(bytes.error());
    return *bytes / frameBytes;
}

Status CoreS3Stream::read(int16_t* stereo, size_t frames) {
    auto* bytes = reinterpret_cast<uint8_t*>(stereo);
    size_t done = 0;
    return transfer(frames * frameBytes, done, [&](size_t offset, size_t remaining, auto wait) {
        auto config = config_;
        lhal::v2::i2s::RxAccessor rx(bus_, config.setLockWait(wait).setReadTimeout(wait));
        return rx.read(bytes + offset, remaining);
    });
}

Status CoreS3Stream::write(const int16_t* stereo, size_t frames, size_t& accepted) {
    const auto* bytes = reinterpret_cast<const uint8_t*>(stereo);
    size_t done = 0;
    auto result = transfer(frames * frameBytes, done, [&](size_t offset, size_t remaining, auto wait) {
        auto config = config_;
        lhal::v2::i2s::TxAccessor tx(bus_, config.setLockWait(wait).setWriteTimeout(wait));
        auto written = tx.write(bytes + offset, remaining);
        if (!written.has_value())
            done += std::min(remaining, tx.partialWriteAccepted());
        return written;
    });
    accepted = done / frameBytes;
    return result;
}

CoreS3Stream::DuplexSession::DuplexSession(const CoreS3Stream& stream)
    : io_(stream.bus_, stream.config_),
      active_(stream.input_ && stream.output_ && io_.beginAccess().has_value()) {
}

bool CoreS3Stream::DuplexSession::exchange(const Block& output, Block& input) {
    if (!active_)
        return false;
    const auto sent = io_.tx().write(reinterpret_cast<const uint8_t*>(output), sizeof(output));
    if (!sent.has_value() || *sent != sizeof(output))
        return false;
    const auto received = io_.rx().read(reinterpret_cast<uint8_t*>(input), sizeof(input));
    return received.has_value() && *received == sizeof(input);
}

bool CoreS3Stream::close() {
    if (!input_ && !output_)
        return true;
    bool ok = true;
    if (output_) {
        ok = mute(true);
        ok = amplifier(0x04, 0x4000) && ok;
        ok = speakerPower(false) && ok;
    }
    if (input_)
        ok = microphone(0x00, 0xff) && ok;
    ok = lhal::v2::DefaultHal.I2S.close(bus_).has_value() && ok;
    input_ = output_ = false;
    return ok;
}

} // namespace stackchan::voice
