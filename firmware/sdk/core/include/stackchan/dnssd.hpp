#pragma once
#include "stackchan/dnssd_abi.h"
namespace stackchan {
struct DnsSd {
    Result<uint32_t> claim(Text host) const {
        sc_dns_claim request{};
        if (!host.size || host.size >= sizeof(request.host))
            return Result<uint32_t>::err(SC_INVALID);
        detail::copy(request.host, host.data, host.size);
        return detail::call(SC_DNS_CLAIM, &request, sizeof(request)).map([&](Unit) { return request.state; });
    }
    Status advertise(sc_dns_service& s) const { return op(SC_DNS_ADVERTISE, s); }
    Status updateTXT(sc_dns_service& s) const { return op(SC_DNS_UPDATE, s); }
    Status discover(sc_dns_service& s) const { return op(SC_DNS_DISCOVER, s); }
    Status next(sc_dns_service& s) const { return op(SC_DNS_NEXT, s); }
    Status close() const { return detail::call(SC_DNS_CLOSE); }
    static Status txt(sc_dns_service& s, Text key, Text value) {
        unsigned n = key.size + 1 + value.size;
        if (!key.size || key.size > 254 || value.size > 254 || n > 255 || s.txt_size + n + 1 > sizeof(s.txt))
            return Status::err(SC_LIMIT);
        for (unsigned i = 0; i < key.size; ++i)
            if (key.data[i] == '=' || uint8_t(key.data[i]) < 32 || uint8_t(key.data[i]) > 126)
                return Status::err(SC_INVALID);
        auto* p = s.txt + s.txt_size;
        *p++ = n;
        detail::copy(p, key.data, key.size);
        p += key.size;
        *p++ = '=';
        detail::copy(p, value.data, value.size);
        s.txt_size += n + 1;
        return Status::ok({});
    }
    static Text getTXT(const sc_dns_service& s, Text key) {
        for (unsigned pos = 0; pos < s.txt_size && s.txt_size <= sizeof(s.txt);) {
            unsigned n = s.txt[pos++];
            if (n > s.txt_size - pos)
                break;
            const auto* p = reinterpret_cast<const char*>(s.txt + pos);
            if (n > key.size && p[key.size] == '=') {
                unsigned i = 0;
                while (i < key.size && p[i] == key.data[i])
                    ++i;
                if (i == key.size)
                    return {p + i + 1, n - i - 1};
            }
            pos += n;
        }
        return {};
    }

  private:
    static Status op(unsigned code, sc_dns_service& s) { return detail::call(code, &s, sizeof(s)); }
};
} // namespace stackchan
