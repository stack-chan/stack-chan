// SPDX-License-Identifier: LGPL-3.0-or-later
// Register protocol adapted from Moddable SDK 10.0.2 st25r3916.js, Copyright Moddable Tech, Inc.
#pragma once
#include "../../../stackchan-idf/sdk/include/stackchan/rfid_abi.h"
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace stackchan::rfid {
class RadioBus {
  public:
    virtual bool write(uint8_t prefix, const uint8_t* bytes, size_t size) = 0;
    virtual bool read(uint8_t prefix, uint8_t* bytes, size_t size) = 0;
    virtual void delay(unsigned ms) = 0;
    virtual int64_t now() = 0;
    virtual ~RadioBus() = default;
};
class ST25R3916 {
    RadioBus& bus_;
    bool ioError_{};
    uint8_t irq_[4]{}, fifo_[64]{};
    unsigned fifoSize_{}, misses_{};
    bool send(uint8_t op, const uint8_t* data = nullptr, size_t n = 0) {
        if (!bus_.write(op, data, n))
            ioError_ = true;
        return !ioError_;
    }
    bool receive(uint8_t op, uint8_t* data, size_t n) {
        if (!bus_.read(op, data, n))
            ioError_ = true;
        return !ioError_;
    }
    uint8_t reg(uint8_t address) {
        uint8_t value{};
        receive(address | 0x40, &value, 1);
        return value;
    }
    bool set(uint8_t address, uint8_t value) { return send(address, &value, 1); }
    bool bits(uint8_t address, uint8_t keep, uint8_t add) {
        auto value = reg(address);
        return !ioError_ && set(address, (value & keep) | add);
    }
    bool wait(unsigned index, uint8_t mask, unsigned ms) {
        auto end = bus_.now() + ms;
        for (;;) {
            if (!receive(0x5a, irq_, 4))
                return false;
            if (irq_[index] & mask)
                return true;
            if (bus_.now() >= end)
                return false;
            bus_.delay(1);
        }
    }
    bool field() {
        send(0xd6);
        wait(1, 0x80, 20);
        send(0xc2);
        send(0xd5);
        bits(2, 0xfb, 0);
        set(3, 8);
        set(4, 0);
        set(0x28, 0x70);
        set(5, 0);
        const uint8_t cfg[]{8, 0x2d, 0, 0}, nfca[]{0x0c, 0x51, 0};
        send(0x0b, cfg, 4);
        send(0xfb, nfca, 3);
        send(0xc8);
        bus_.delay(5);
        return bits(2, 0xff, 0x48);
    }
    bool fifo() {
        uint8_t status[2]{};
        if (!receive(0x5e, status, 2))
            return false;
        fifoSize_ = status[0] + ((status[1] & 0xc0) << 2);
        return fifoSize_ && fifoSize_ <= sizeof(fifo_) && receive(0x9f, fifo_, fifoSize_);
    }
    bool request(uint8_t command) {
        return set(5, 0) && bits(10, 0xff, 0x80) && send(0xdb) && receive(0x5a, irq_, 4) && send(command) &&
               wait(0, 0x10, 10) && fifo() && fifoSize_ >= 2;
    }
    bool transceive(const uint8_t* data, unsigned size, bool crc) {
        return send(0xdb) && send(0x80, data, size) && set(0x22, (size * 8) >> 8) &&
               set(0x23, (size * 8) & 255) && receive(0x5a, irq_, 4) && send(crc ? 0xc4 : 0xc5) &&
               wait(0, 0x08, 5) && ((irq_[0] & 0x10) || wait(0, 0x10, 10)) && fifo();
    }

  public:
    explicit ST25R3916(RadioBus& bus) : bus_(bus) {}
    bool open() {
        ioError_ = false;
        misses_ = 0;
        if ((reg(0x3f) >> 3) != 5 || ioError_)
            return false;
        send(0xc2);
        bus_.delay(2);
        send(0xc0);
        bus_.delay(10);
        const uint8_t test[]{4, 0x10};
        send(0xfc, test, 2);
        set(0, 0x10);
        set(1, 0xa4);
        set(0x16, 0);
        set(0x17, 0);
        receive(0x5a, irq_, 4);
        bool ok = set(2, 0x83) && wait(0, 0x80, 50) && (reg(0x31) & 0x10) && field();
        if (!ok)
            close();
        return ok;
    }
    bool close() {
        ioError_ = false;
        send(0xc2);
        return bits(2, 0xb7, 0);
    }
    bool activate(sc_rfid_card& out) {
        ioError_ = false;
        out = {};
        if (misses_ >= 8) {
            misses_ = 0;
            if (!field())
                return false;
        }
        if (!request(0xc7) && !request(0xc6)) {
            ++misses_;
            return !ioError_;
        }
        for (unsigned level = 0; level < 3; ++level) {
            uint8_t q[7]{uint8_t(0x93 + 2 * level), 0x20};
            if (!set(5, 1) || !bits(10, 0x7f, 0) || !transceive(q, 2, false) || fifoSize_ < 5)
                return false;
            if ((fifo_[0] ^ fifo_[1] ^ fifo_[2] ^ fifo_[3]) != fifo_[4])
                return false;
            q[1] = 0x70;
            std::memcpy(q + 2, fifo_, 5);
            if (!set(5, 0) || !transceive(q, 7, true))
                return false;
            unsigned n = q[2] == 0x88 ? 3 : 4;
            if (out.length + n > sizeof(out.uid))
                return false;
            std::memcpy(out.uid + out.length, q + (n == 3 ? 3 : 2), n);
            out.length += n;
            if (n == 4) {
                out.sak = fifo_[0];
                misses_ = 0;
                return true;
            }
        }
        return false;
    }
    void halt() {
        const uint8_t cmd[]{0x50, 0};
        set(5, 0);
        send(0xdb);
        send(0x80, cmd, 2);
        set(0x22, 0);
        set(0x23, 16);
        receive(0x5a, irq_, 4);
        send(0xc4);
        wait(0, 0x08, 5);
    }
    bool readPages(uint8_t page, uint8_t (&bytes)[16]) {
        const uint8_t q[]{0x30, page};
        if (!transceive(q, 2, true) || fifoSize_ < 16)
            return false;
        std::memcpy(bytes, fifo_, 16);
        return true;
    }
    bool writePage(uint8_t page, const uint8_t* data) {
        uint8_t q[]{0xa2, page, data[0], data[1], data[2], data[3]};
        if (!transceive(q, 6, true) || (fifo_[0] & 15) != 10)
            return false;
        bus_.delay(5);
        return true;
    }
};
} // namespace stackchan::rfid
